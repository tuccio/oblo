#include <oblo/renderer/nodes/reflections/rt_reflections.hpp>

#include <oblo/core/random_generator.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/core/utility.hpp>
#include <oblo/renderer/draw/binding_table.hpp>
#include <oblo/renderer/draw/compute_pass_initializer.hpp>
#include <oblo/renderer/graph/node_common.hpp>

namespace oblo
{
    namespace
    {
        constexpr f32 kHitDistParamA = 10.f;
        constexpr f32 kHitDistParamB = 0.f;
        constexpr f32 kHitDistParamC = 1.f;
    }

    void rt_reflections::init(const frame_graph_init_context& ctx)
    {
        rtPass = ctx.register_compute_pass({
            .name = "Ray-Traced Reflections",
            .shaderSourcePath = "./vulkan/shaders/reflections/rt_reflections.slang",
        });
    }

    void rt_reflections::build(const frame_graph_build_context& ctx)
    {
        const bool halfRes = ctx.access(inHalfRes);

        string_builder halfResDefine;
        halfResDefine.format("HALF_RES {}", u32{halfRes});

        const hashed_string_view defines[] = {halfResDefine.as<hashed_string_view>()};

        const auto pass = ctx.compute_pass(rtPass, {.defines = defines});
        rtPassInstance = pass.get();

        const auto fullRes = ctx.access(inResolution);
        const vec2u resolution =
            halfRes ? vec2u{round_up_div(fullRes.x, 2u), round_up_div(fullRes.y, 2u)} : fullRes;

        pass.acquire(inCameraBuffer, buffer_usage::uniform);
        pass.acquire(inLightConfig, buffer_usage::uniform);
        pass.acquire(inLightBuffer, buffer_usage::storage_read);
        pass.acquire(inSkyboxSettingsBuffer, buffer_usage::uniform);
        pass.acquire(inMeshDatabase, buffer_usage::storage_read);
        acquire_instance_tables(ctx, pass, inInstanceTables, inInstanceBuffers, buffer_usage::storage_read);

        pass.acquire(inSurfelsGrid, buffer_usage::storage_read);
        pass.acquire(inSurfelsGridHeader, buffer_usage::storage_read);
        pass.acquire(inSurfelsGridData, buffer_usage::storage_read);
        pass.acquire(inSurfelsGridHashMap, buffer_usage::storage_read);
        pass.acquire(inSurfelsData, buffer_usage::storage_read);
        pass.acquire(inSurfelsLightingData, buffer_usage::storage_read);
        pass.acquire(inOutSurfelsLastUsage, buffer_usage::storage_write);

        pass.acquire(inDepthBuffer, texture_usage::shader_read);
        pass.acquire(inGBuffer1, texture_usage::storage_read);
        pass.acquire(inVisibilityBuffer, texture_usage::storage_read);

        pass.create(outReflections,
            {
                .width = resolution.x,
                .height = resolution.y,
                .format = gpu::image_format::r16g16b16a16_sfloat,
                .debugLabel = "RT Reflections Raw",
            },
            texture_usage::storage_write);

        randomSeed = ctx.get_random_generator().generate();
    }

    void rt_reflections::execute(const frame_graph_execute_context& ctx)
    {
        binding_table bindingTable;

        bindingTable.bind_buffers({
            {"b_CameraBuffer"_hsv, inCameraBuffer},
            {"b_LightConfig"_hsv, inLightConfig},
            {"b_LightData"_hsv, inLightBuffer},
            {"b_SkyboxSettings"_hsv, inSkyboxSettingsBuffer},
            {"b_MeshTables"_hsv, inMeshDatabase},
            {"b_InstanceTables"_hsv, inInstanceTables},
            {"b_SurfelsGrid"_hsv, inSurfelsGrid},
            {"b_SurfelsGridHeader"_hsv, inSurfelsGridHeader},
            {"b_SurfelsGridData"_hsv, inSurfelsGridData},
            {"b_SurfelsGridHashMap"_hsv, inSurfelsGridHashMap},
            {"b_SurfelsData"_hsv, inSurfelsData},
            {"b_InSurfelsLighting"_hsv, inSurfelsLightingData},
            {"b_SurfelsLastUsage"_hsv, inOutSurfelsLastUsage},
        });

        bindingTable.bind_textures({
            {"t_InDepthBuffer"_hsv, inDepthBuffer},
            {"t_InGBuffer1"_hsv, inGBuffer1},
            {"t_InVisibilityBuffer"_hsv, inVisibilityBuffer},
            {"t_OutReflections"_hsv, outReflections},
        });

        bindingTable.bind("u_SceneTLAS"_hsv, inSceneTlas);

        if (const auto pass = ctx.begin_pass(rtPassInstance))
        {
            const vec2u resolution = ctx.get_resolution(outReflections);

            struct push_constants
            {
                u32 randomSeed;
                f32 rayBias;
                f32 maxDistance;
                f32 roughnessThreshold;
                u32 frameIndex;
                f32 hitDistParamA;
                f32 hitDistParamB;
                f32 hitDistParamC;
            };

            const push_constants constants{
                .randomSeed = randomSeed,
                .rayBias = 0.01f,
                .maxDistance = ctx.access(inMaxDistance),
                .roughnessThreshold = ctx.access(inRoughnessThreshold),
                .frameIndex = ctx.get_current_frames_count(),
                .hitDistParamA = kHitDistParamA,
                .hitDistParamB = kHitDistParamB,
                .hitDistParamC = kHitDistParamC,
            };

            ctx.bind_descriptor_sets(bindingTable);
            ctx.push_constants(gpu::shader_stage::compute, 0, as_bytes(span{&constants, 1}));
            ctx.dispatch_compute(round_up_div(resolution.x, 8u), round_up_div(resolution.y, 8u), 1);

            ctx.end_pass();
        }
    }
}
