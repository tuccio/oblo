#include <oblo/renderer/nodes/visibility/visibility_lighting.hpp>

#include <oblo/core/allocation_helpers.hpp>
#include <oblo/core/buffered_array.hpp>
#include <oblo/core/unreachable.hpp>
#include <oblo/core/utility.hpp>
#include <oblo/math/vec2u.hpp>
#include <oblo/renderer/data/draw_buffer_data.hpp>
#include <oblo/renderer/data/light_visibility_event.hpp>
#include <oblo/renderer/data/picking_configuration.hpp>
#include <oblo/renderer/draw/compute_pass_initializer.hpp>
#include <oblo/renderer/graph/node_common.hpp>
#include <oblo/renderer/nodes/visibility/material_classify.hpp>

namespace oblo
{
    void visibility_gbuffer::init(const frame_graph_init_context& ctx)
    {
        gbufferPass = ctx.register_compute_pass({
            .name = "GBuffer Pass",
            .shaderSourcePath = "./vulkan/shaders/visibility/visibility_gbuffer.slang",
        });
    }

    void visibility_gbuffer::build(const frame_graph_build_context& ctx)
    {
        writeMotionVectors = ctx.is_active_output(outMotionVectors);

        const hashed_string_view defines[] = {
            writeMotionVectors ? "OUT_MOTION_VECTORS 1"_hsv : "OUT_MOTION_VECTORS 0"_hsv,
        };

        const auto pass = ctx.compute_pass(gbufferPass, {.defines = defines});
        gbufferPassInstance = pass.get();

        pass.acquire(inVisibilityBuffer, texture_usage::storage_read);

        const auto resolution = ctx.access(inResolution);

        pass.create(outGBuffer0,
            {
                .width = resolution.x,
                .height = resolution.y,
                .format = gpu::image_format::r8g8b8a8_unorm,
                .debugLabel = "GBuffer 0",
            },
            texture_usage::storage_write);

        pass.create(outGBuffer1,
            {
                .width = resolution.x,
                .height = resolution.y,
                .format = gpu::image_format::a2b10g10r10_unorm_pack32,
                .debugLabel = "GBuffer 1",
            },
            texture_usage::storage_write);

        pass.create(outGBuffer2,
            {
                .width = resolution.x,
                .height = resolution.y,
                .format = gpu::image_format::b10g11r11_ufloat_pack32,
                .debugLabel = "GBuffer 2",
            },
            texture_usage::storage_write);

        if (writeMotionVectors)
        {
            pass.create(outMotionVectors,
                {
                    .width = resolution.x,
                    .height = resolution.y,
                    .format = gpu::image_format::r16g16_sfloat,
                    .debugLabel = "Motion Vectors",
                },
                texture_usage::storage_write);
        }

        pass.acquire(inCameraBuffer, buffer_usage::uniform);
        pass.acquire(inMeshDatabase, buffer_usage::storage_read);
        pass.acquire(inEntitySetBuffer, buffer_usage::storage_read);

        acquire_instance_tables(ctx, pass, inInstanceTables, inInstanceBuffers, buffer_usage::storage_read);
    }

    void visibility_gbuffer::execute(const frame_graph_execute_context& ctx)
    {
        binding_table bindingTable;

        bindingTable.bind_buffers({
            {"b_InstanceTables"_hsv, inInstanceTables},
            {"b_MeshTables"_hsv, inMeshDatabase},
            {"b_CameraBuffer"_hsv, inCameraBuffer},
            {"b_EcsEntitySet"_hsv, inEntitySetBuffer},
        });

        bindingTable.bind_textures({
            {"t_InVisibilityBuffer"_hsv, inVisibilityBuffer},
            {"t_OutGBuffer0"_hsv, outGBuffer0},
            {"t_OutGBuffer1"_hsv, outGBuffer1},
            {"t_OutGBuffer2"_hsv, outGBuffer2},
        });

        if (writeMotionVectors)
        {
            bindingTable.bind_textures({
                {"t_OutMotionVectors"_hsv, outMotionVectors},
            });
        }

        if (const auto pass = ctx.begin_pass(gbufferPassInstance))
        {
            const auto resolution = ctx.access(inResolution);

            ctx.bind_descriptor_sets(bindingTable);

            ctx.dispatch_compute(round_up_div(resolution.x, 8u), round_up_div(resolution.y, 8u), 1);

            ctx.end_pass();
        }
    }

    void deferred_lighting::init(const frame_graph_init_context& ctx)
    {
        lightingPass = ctx.register_compute_pass({
            .name = "Lighting Pass",
            .shaderSourcePath = "./vulkan/shaders/deferred/deferred_lighting.slang",
            .entryPoint = "main_direct",
        });

        lightingGIPass = ctx.register_compute_pass({
            .name = "Lighting Pass (Surfels GI)",
            .shaderSourcePath = "./vulkan/shaders/deferred/deferred_lighting.slang",
            .entryPoint = "main_surfels_gi",
        });
    }

    void deferred_lighting::build(const frame_graph_build_context& ctx)
    {
        const bool withGI = ctx.has_source(inSurfelGI);
        const bool withReflections = withGI && ctx.has_source(inReflections);
        const bool isLayered = ctx.access(inLayered);
        const bool withSkyboxIBL = !withGI && ctx.access(inSkyboxIBL);

        const hashed_string_view defines[] = {
            withReflections ? "USE_REFLECTIONS 1"_hsv : "USE_REFLECTIONS 0"_hsv,
            isLayered ? "USE_LAYERED 1"_hsv : "USE_LAYERED 0"_hsv,
            withSkyboxIBL ? "USE_SKYBOX_IBL 1"_hsv : "USE_SKYBOX_IBL 0"_hsv,
        };

        const auto pass = ctx.compute_pass(withGI ? lightingGIPass : lightingPass, {.defines = defines});
        lightingPassInstance = pass.get();

        const auto resolution = ctx.access(inResolution);

        if (isLayered && ctx.has_source(inShadedImage) && ctx.has_source(inDiffuseSSS))
        {
            pass.acquire(inShadedImage, texture_usage::storage_write);
            pass.acquire(inDiffuseSSS, texture_usage::storage_write);
            ctx.reroute(inShadedImage, outShadedImage);
            ctx.reroute(inDiffuseSSS, outDiffuseSSS);
        }
        else
        {
            pass.create(outShadedImage,
                {
                    .width = resolution.x,
                    .height = resolution.y,
                    .format = gpu::image_format::r16g16b16a16_sfloat,
                },
                texture_usage::storage_write);

            pass.create(outDiffuseSSS,
                {
                    .width = resolution.x,
                    .height = resolution.y,
                    .format = gpu::image_format::r16g16b16a16_sfloat,
                    .debugLabel = "Diffuse SSS",
                },
                texture_usage::storage_write);
        }

        pass.acquire(inTileList, buffer_usage::storage_read);
        pass.acquire(inIndirectArgs, buffer_usage::indirect);

        pass.acquire(inCameraBuffer, buffer_usage::uniform);
        pass.acquire(inLightConfig, buffer_usage::uniform);
        pass.acquire(inLightBuffer, buffer_usage::storage_read);
        pass.acquire(inSkyboxSettingsBuffer, buffer_usage::uniform);

        if (withGI)
        {
            pass.acquire(inSurfelGI, texture_usage::shader_read);
            pass.acquire(inAmbientOcclusion, texture_usage::shader_read);
        }

        if (withReflections)
        {
            pass.acquire(inReflections, texture_usage::shader_read);
        }

        const auto lights = ctx.access(inLights);

        auto shadowMaps = allocate_n_span<h32<resident_texture>>(ctx.get_frame_allocator(), lights.size());
        std::uninitialized_value_construct_n(shadowMaps.data(), shadowMaps.size());

        // We register all shadow maps
        for (const auto& e : ctx.access(inShadowSink))
        {
            shadowMaps[e.lightIndex] = pass.acquire_bindless(e.resource, texture_usage::shader_read);
        }

        pass.create(outShadowMaps,
            {
                .size = narrow_cast<u32>(shadowMaps.size_bytes()),
                .data = as_bytes(shadowMaps),
            },
            buffer_usage::storage_read);

        pass.acquire(inGBuffer0, texture_usage::storage_read);
        pass.acquire(inGBuffer1, texture_usage::storage_read);
        pass.acquire(inGBuffer2, texture_usage::storage_read);
        pass.acquire(inVisibilityBuffer, texture_usage::storage_read);
        pass.acquire(inDepthBuffer, texture_usage::shader_read);

        acquire_instance_tables(ctx, pass, inInstanceTables, inInstanceBuffers, buffer_usage::storage_read);
    }

    void deferred_lighting::execute(const frame_graph_execute_context& ctx)
    {
        binding_table bindingTable;

        bindingTable.bind_buffers({
            {"b_LightData"_hsv, inLightBuffer},
            {"b_LightConfig"_hsv, inLightConfig},
            {"b_CameraBuffer"_hsv, inCameraBuffer},
            {"b_ShadowMaps"_hsv, outShadowMaps},
            {"b_SkyboxSettings"_hsv, inSkyboxSettingsBuffer},
            {"b_InstanceTables"_hsv, inInstanceTables},
            {"b_TileList"_hsv, inTileList},
        });

        bindingTable.bind_textures({
            {"t_InGBuffer0"_hsv, inGBuffer0},
            {"t_InGBuffer1"_hsv, inGBuffer1},
            {"t_InGBuffer2"_hsv, inGBuffer2},
            {"t_InVisibilityBuffer"_hsv, inVisibilityBuffer},
            {"t_InDepthBuffer"_hsv, inDepthBuffer},
            {"t_OutShadedImage"_hsv, outShadedImage},
            {"t_OutDiffuseSSS"_hsv, outDiffuseSSS},
        });

        if (ctx.has_source(inSurfelGI))
        {
            bindingTable.bind_textures({
                {"t_InSurfelGI"_hsv, inSurfelGI},
                {"t_InAmbientOcclusion"_hsv, inAmbientOcclusion},
            });

            if (ctx.has_source(inReflections))
            {
                bindingTable.bind_textures({
                    {"t_InReflections"_hsv, inReflections},
                });
            }
        }

        if (const auto pass = ctx.begin_pass(lightingPassInstance))
        {
            const bool isLayered = ctx.access(inLayered);
            ctx.bind_descriptor_sets(bindingTable);
            ctx.dispatch_compute_indirect(inIndirectArgs,
                isLayered ? material_classify::kOffsetLayered : material_classify::kOffsetStandard);
            ctx.end_pass();
        }
    }

    void visibility_debug::init(const frame_graph_init_context& ctx)
    {
        const auto registerMode = [&ctx](string_view entryPoint)
        {
            return ctx.register_compute_pass({
                .name = "Debug Pass",
                .shaderSourcePath = "./vulkan/shaders/visibility/visibility_debug.slang",
                .entryPoint = entryPoint,
            });
        };

        debugPasses.passes[u32(visibility_debug_mode::albedo)] = registerMode("out_albedo");
        debugPasses.passes[u32(visibility_debug_mode::normal_map)] = registerMode("out_normal_map");
        debugPasses.passes[u32(visibility_debug_mode::normals)] = registerMode("out_normals");
        debugPasses.passes[u32(visibility_debug_mode::tangents)] = registerMode("out_tangents");
        debugPasses.passes[u32(visibility_debug_mode::bitangents)] = registerMode("out_bitangents");
        debugPasses.passes[u32(visibility_debug_mode::uv0)] = registerMode("out_uv0");
        debugPasses.passes[u32(visibility_debug_mode::meshlet)] = registerMode("out_meshlet");
        debugPasses.passes[u32(visibility_debug_mode::metalness)] = registerMode("out_metalness");
        debugPasses.passes[u32(visibility_debug_mode::roughness)] = registerMode("out_roughness");
        debugPasses.passes[u32(visibility_debug_mode::emissive)] = registerMode("out_emissive");
    }

    void visibility_debug::build(const frame_graph_build_context& ctx)
    {
        const auto debugMode = ctx.access(inDebugMode);
        const h32<compute_pass> pass = debugPasses.passes[u32(debugMode)];
        OBLO_ASSERT(pass);

        const auto passBuilder = ctx.compute_pass(pass, {});
        debugPassInstance = passBuilder.get();

        const auto resolution = ctx.access(inResolution);

        passBuilder.acquire(inVisibilityBuffer, texture_usage::storage_read);

        passBuilder.create(outShadedImage,
            {
                .width = resolution.x,
                .height = resolution.y,
                .format = gpu::image_format::r8g8b8a8_unorm,
            },
            texture_usage::storage_write);

        passBuilder.acquire(inCameraBuffer, buffer_usage::uniform);

        passBuilder.acquire(inMeshDatabase, buffer_usage::storage_read);

        acquire_instance_tables(ctx, passBuilder, inInstanceTables, inInstanceBuffers, buffer_usage::storage_read);
    }

    void visibility_debug::execute(const frame_graph_execute_context& ctx)
    {
        binding_table bindingTable;

        bindingTable.bind_buffers({
            {"b_InstanceTables"_hsv, inInstanceTables},
            {"b_MeshTables"_hsv, inMeshDatabase},
            {"b_CameraBuffer"_hsv, inCameraBuffer},
        });

        bindingTable.bind_textures({
            {"t_InVisibilityBuffer"_hsv, inVisibilityBuffer},
            {"t_OutShadedImage"_hsv, outShadedImage},
        });

        if (const auto pass = ctx.begin_pass(debugPassInstance))
        {
            const auto resolution = ctx.access(inResolution);

            ctx.bind_descriptor_sets(bindingTable);

            ctx.dispatch_compute(round_up_div(resolution.x, 8u), round_up_div(resolution.y, 8u), 1);

            ctx.end_pass();
        }
    }
}
