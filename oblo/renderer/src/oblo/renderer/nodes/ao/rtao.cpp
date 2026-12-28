#include <oblo/renderer/nodes/ao/rtao.hpp>

#include <oblo/core/random_generator.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/math/vec2u.hpp>
#include <oblo/renderer/draw/binding_table.hpp>
#include <oblo/renderer/draw/compute_pass_initializer.hpp>
#include <oblo/renderer/graph/node_common.hpp>

namespace oblo
{
    void rtao::init(const frame_graph_init_context& ctx)
    {
        rtPass = ctx.register_compute_pass({
            .name = "Ray-Traced Ambient Occlusion",
            .shaderSourcePath = "./vulkan/shaders/ao/rtao.slang",
        });
    }

    void rtao::build(const frame_graph_build_context& ctx)
    {
        const bool halfRes = ctx.access(inHalfRes);

        string_builder halfResDefine;
        halfResDefine.format("HALF_RES {}", u32{halfRes});

        const hashed_string_view defines[] = {halfResDefine.as<hashed_string_view>()};

        const auto pass = ctx.compute_pass(rtPass, {.defines = defines});
        rtPassInstance = pass.get();

        pass.acquire(inCameraBuffer, buffer_usage::uniform);
        pass.acquire(inDepthBuffer, texture_usage::shader_read);
        pass.acquire(inGBuffer1, texture_usage::storage_read);

        const auto gbufferInit = ctx.get_current_initializer(inDepthBuffer).value_or({});
        const vec2u outRes = halfRes ? vec2u{round_up_div(gbufferInit.width, 2u), round_up_div(gbufferInit.height, 2u)}
                                     : vec2u{gbufferInit.width, gbufferInit.height};

        pass.create(outRTAmbientOcclusion,
            {
                .width = outRes.x,
                .height = outRes.y,
                .format = gpu::image_format::r8_unorm,
            },
            texture_usage::storage_write);

        pass.create(inOutHistory,
            {
                .width = gbufferInit.width,
                .height = gbufferInit.height,
                .format = gpu::image_format::r8_unorm,
                .stableId = stable_id_gen{}.make_texture(0),
            },
            texture_usage::storage_read);

        pass.create(inOutHistorySamplesCount,
            {
                .width = gbufferInit.width,
                .height = gbufferInit.height,
                .format = gpu::image_format::r8_uint,
                .stableId = stable_id_gen{}.make_texture(0),
            },
            texture_usage::storage_write);

        pass.acquire(inDisocclusionMask, texture_usage::storage_read);
        pass.acquire(inMotionVectors, texture_usage::storage_read);
        pass.acquire(inMeshDatabase, buffer_usage::storage_read);
        acquire_instance_tables(ctx, pass, inInstanceTables, inInstanceBuffers, buffer_usage::storage_read);

        randomSeed = ctx.get_random_generator().generate();
    }

    void rtao::execute(const frame_graph_execute_context& ctx)
    {
        binding_table bindingTable;

        bindingTable.bind_buffers({
            {"b_CameraBuffer"_hsv, inCameraBuffer},
            {"b_MeshTables"_hsv, inMeshDatabase},
            {"b_InstanceTables"_hsv, inInstanceTables},
        });

        bindingTable.bind_textures({
            {"t_InDepthBuffer"_hsv, inDepthBuffer},
            {"t_InGBuffer1"_hsv, inGBuffer1},
            {"t_OutAO"_hsv, outRTAmbientOcclusion},
            {"t_InHistory"_hsv, inOutHistory},
            {"t_InOutSamplesCount"_hsv, inOutHistorySamplesCount},
            {"t_InDisocclusionMask"_hsv, inDisocclusionMask},
            {"t_InMotionVectors"_hsv, inMotionVectors},
        });

        bindingTable.bind("u_SceneTLAS"_hsv, inSceneTlas);

        if (const auto pass = ctx.begin_pass(rtPassInstance))
        {
            const vec2u resolution = ctx.get_resolution(outRTAmbientOcclusion);

            struct push_constants
            {
                u32 randomSeed;
                f32 aoBias;
                f32 aoMaxDistance;
                f32 aoMaxHistoryWeight;
                u32 frameIndex;
            };

            const push_constants constants{
                .randomSeed = randomSeed,
                .aoBias = ctx.access(inBias),
                .aoMaxDistance = ctx.access(inMaxDistance),
                .aoMaxHistoryWeight = ctx.access(inMaxHistoryWeight),
                .frameIndex = ctx.get_current_frames_count(),
            };

            ctx.bind_descriptor_sets(bindingTable);

            ctx.push_constants(gpu::shader_stage::compute, 0, as_bytes(span{&constants, 1}));

            ctx.dispatch_compute(round_up_div(resolution.x, 8u), round_up_div(resolution.y, 8u), 1);

            ctx.end_pass();
        }
    }
}
