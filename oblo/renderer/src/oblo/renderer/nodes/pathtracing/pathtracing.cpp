#include <oblo/renderer/nodes/pathtracing/pathtracing.hpp>

#include <oblo/core/random_generator.hpp>
#include <oblo/gpu/structs.hpp>
#include <oblo/math/vec2u.hpp>
#include <oblo/renderer/data/draw_buffer_data.hpp>
#include <oblo/renderer/draw/binding_table.hpp>
#include <oblo/renderer/draw/raytracing_pass_initializer.hpp>
#include <oblo/renderer/graph/node_common.hpp>

namespace oblo
{
    void pathtracing::init(const frame_graph_init_context& ctx)
    {
        ptPass = ctx.register_raytracing_pass({
            .name = "Path-Tracing Pass",
            .generation = "./vulkan/shaders/pathtracing/pathtracing_gen.rgen.slang",
            .miss =
                {
                    "./vulkan/shaders/pathtracing/pathtracing_miss.rmiss.slang",
                    "./vulkan/shaders/pathtracing/pathtracing_shadow.rmiss.slang",
                },
            .hitGroups =
                {
                    {
                        .type = gpu::raytracing_hit_type::triangle,
                        .shaders =
                            {
                                "./vulkan/shaders/pathtracing/pathtracing_hit.rchit.slang",
                                "./vulkan/shaders/renderer/alpha_mask.rahit.slang",
                            },
                    },
                },
        });
    }

    void pathtracing::build(const frame_graph_build_context& ctx)
    {
        const auto resolution = ctx.access(inResolution);
        const bool useVisibilityBuffer = ctx.has_source(inVisibilityBuffer) && ctx.access(inUseVisibilityBuffer);

        const hashed_string_view defines[] = {
            useVisibilityBuffer ? "USE_VISIBILITY_BUFFER 1"_hsv : "USE_VISIBILITY_BUFFER 0"_hsv,
        };

        const auto pass = ctx.raytracing_pass(ptPass,
            {
                .maxPipelineRayRecursionDepth = 2u,
                .defines = defines,
            });
        ptPassInstance = pass.get();

        pass.create(outDiffRadianceHitDist,
            {
                .width = resolution.x,
                .height = resolution.y,
                .format = gpu::image_format::r16g16b16a16_sfloat,
            },
            texture_usage::storage_write);

        pass.create(outSpecRadianceHitDist,
            {
                .width = resolution.x,
                .height = resolution.y,
                .format = gpu::image_format::r16g16b16a16_sfloat,
            },
            texture_usage::storage_write);

        pass.create(outAlbedo,
            {
                .width = resolution.x,
                .height = resolution.y,
                .format = gpu::image_format::r16g16b16a16_sfloat,
            },
            texture_usage::storage_write);

        pass.create(outEmissive,
            {
                .width = resolution.x,
                .height = resolution.y,
                .format = gpu::image_format::r16g16b16a16_sfloat,
            },
            texture_usage::storage_write);

        pass.create(outViewZ,
            {
                .width = resolution.x,
                .height = resolution.y,
                .format = gpu::image_format::r32_sfloat,
            },
            texture_usage::storage_write);

        pass.create(outNormalRoughness,
            {
                .width = resolution.x,
                .height = resolution.y,
                .format = gpu::image_format::a2b10g10r10_unorm_pack32,
            },
            texture_usage::storage_write);

        pass.acquire(inCameraBuffer, buffer_usage::uniform);

        pass.acquire(inLightConfig, buffer_usage::uniform);
        pass.acquire(inLightBuffer, buffer_usage::storage_read);

        pass.acquire(inSkyboxSettingsBuffer, buffer_usage::uniform);

        pass.acquire(inMeshDatabase, buffer_usage::storage_read);

        if (useVisibilityBuffer)
        {
            pass.acquire(inVisibilityBuffer, texture_usage::storage_read);
            pass.acquire(inEntitySetBuffer, buffer_usage::storage_read);
        }

        acquire_instance_tables(ctx, pass, inInstanceTables, inInstanceBuffers, buffer_usage::storage_read);

        randomSeed = ctx.get_random_generator().generate();
    }

    void pathtracing::execute(const frame_graph_execute_context& ctx)
    {
        binding_table bindingTable;

        const bool useVisibilityBuffer = ctx.has_source(inVisibilityBuffer) && ctx.access(inUseVisibilityBuffer);

        if (useVisibilityBuffer)
        {
            bindingTable.bind_buffers({
                {"b_InstanceTables"_hsv, inInstanceTables},
                {"b_MeshTables"_hsv, inMeshDatabase},
                {"b_CameraBuffer"_hsv, inCameraBuffer},
                {"b_LightConfig"_hsv, inLightConfig},
                {"b_LightData"_hsv, inLightBuffer},
                {"b_SkyboxSettings"_hsv, inSkyboxSettingsBuffer},
                {"b_EcsEntitySet"_hsv, inEntitySetBuffer},
            });
        }
        else
        {
            bindingTable.bind_buffers({
                {"b_InstanceTables"_hsv, inInstanceTables},
                {"b_MeshTables"_hsv, inMeshDatabase},
                {"b_CameraBuffer"_hsv, inCameraBuffer},
                {"b_LightConfig"_hsv, inLightConfig},
                {"b_LightData"_hsv, inLightBuffer},
                {"b_SkyboxSettings"_hsv, inSkyboxSettingsBuffer},
            });
        }

        if (useVisibilityBuffer)
        {
            bindingTable.bind_textures({
                {"t_InVisibilityBuffer"_hsv, inVisibilityBuffer},
                {"t_OutDiffRadianceHitDist"_hsv, outDiffRadianceHitDist},
                {"t_OutSpecRadianceHitDist"_hsv, outSpecRadianceHitDist},
                {"t_OutAlbedo"_hsv, outAlbedo},
                {"t_OutEmissive"_hsv, outEmissive},
                {"t_OutViewZ"_hsv, outViewZ},
                {"t_OutNormalRoughness"_hsv, outNormalRoughness},
            });
        }
        else
        {
            bindingTable.bind_textures({
                {"t_OutDiffRadianceHitDist"_hsv, outDiffRadianceHitDist},
                {"t_OutSpecRadianceHitDist"_hsv, outSpecRadianceHitDist},
                {"t_OutAlbedo"_hsv, outAlbedo},
                {"t_OutEmissive"_hsv, outEmissive},
                {"t_OutViewZ"_hsv, outViewZ},
                {"t_OutNormalRoughness"_hsv, outNormalRoughness},
            });
        }

        bindingTable.bind("u_SceneTLAS"_hsv, inSceneTlas);

        if (const auto pass = ctx.begin_pass(ptPassInstance))
        {
            const auto resolution = ctx.access(inResolution);

            struct push_constants
            {
                u32 randomSeed;
                f32 aoBias;
            };

            const push_constants constants{
                .randomSeed = randomSeed,
            };

            ctx.bind_descriptor_sets(bindingTable);

            ctx.push_constants(gpu::shader_stage::raygen, 0, as_bytes(span{&constants, 1}));

            ctx.trace_rays(resolution.x, resolution.y, 1);

            ctx.end_pass();
        }
    }
}
