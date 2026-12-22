#include <oblo/renderer/nodes/ao/rtao.hpp>

#include <oblo/core/random_generator.hpp>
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
        rtPassInstance = ctx.compute_pass(rtPass, {});

        ctx.acquire(inGBuffer0, texture_usage::storage_read);
        ctx.acquire(inGBuffer1, texture_usage::storage_read);

        const auto gbufferInit = ctx.get_current_initializer(inGBuffer0).value_or({});

        ctx.create(outRTAmbientOcclusion,
            {
                .width = gbufferInit.width,
                .height = gbufferInit.height,
                .format = gpu::image_format::r8_unorm,
            },
            texture_usage::storage_write);

        ctx.create(inOutHistory,
            {
                .width = gbufferInit.width,
                .height = gbufferInit.height,
                .format = gpu::image_format::r8_unorm,
                .isStable = true,
            },
            texture_usage::storage_read);

        ctx.create(inOutHistorySamplesCount,
            {
                .width = gbufferInit.width,
                .height = gbufferInit.height,
                .format = gpu::image_format::r8_uint,
                .isStable = true,
            },
            texture_usage::storage_write);

        ctx.acquire(inDisocclusionMask, texture_usage::storage_read);
        ctx.acquire(inMotionVectors, texture_usage::storage_read);

        randomSeed = ctx.get_random_generator().generate();
    }

    void rtao::execute(const frame_graph_execute_context& ctx)
    {
        binding_table bindingTable;

        bindingTable.bind_textures({
            {"t_InGBuffer0"_hsv, inGBuffer0},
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
            const auto resolution = ctx.get_resolution(outRTAmbientOcclusion);

            struct push_constants
            {
                u32 randomSeed;
                f32 aoBias;
                f32 aoMaxDistance;
                f32 aoMaxHistoryWeight;
            };

            const push_constants constants{
                .randomSeed = randomSeed,
                .aoBias = ctx.access(inBias),
                .aoMaxDistance = ctx.access(inMaxDistance),
                .aoMaxHistoryWeight = ctx.access(inMaxHistoryWeight),
            };

            ctx.bind_descriptor_sets(bindingTable);

            ctx.push_constants(gpu::shader_stage::compute, 0, as_bytes(span{&constants, 1}));

            ctx.dispatch_compute(round_up_div(resolution.x, 8u), round_up_div(resolution.y, 8u), 1);

            ctx.end_pass();
        }
    }
}