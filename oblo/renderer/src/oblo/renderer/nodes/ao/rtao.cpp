#include <oblo/renderer/nodes/ao/rtao.hpp>

#include <oblo/core/random_generator.hpp>
#include <oblo/math/vec2u.hpp>
#include <oblo/renderer/draw/binding_table.hpp>
#include <oblo/renderer/draw/raytracing_pass_initializer.hpp>
#include <oblo/renderer/graph/node_common.hpp>

namespace oblo
{
    void rtao::init(const frame_graph_init_context& ctx)
    {
        rtPass = ctx.register_raytracing_pass({
            .name = "Ray-Traced Ambient Occlusion",
            .generation = "./vulkan/shaders/ao/rtao.rgen.slang",
            .miss = {"./vulkan/shaders/ao/rtao.rmiss.slang"},
            .hitGroups =
                {
                    {
                        .type = gpu::raytracing_hit_type::triangle,
                        .shaders = {"./vulkan/shaders/ao/rtao.rchit.slang"},
                    },
                },
        });
    }

    void rtao::build(const frame_graph_build_context& ctx)
    {
        rtPassInstance = ctx.raytracing_pass(rtPass, {});

        ctx.acquire(inCameraBuffer, buffer_usage::uniform);
        ctx.acquire(inVisibilityBuffer, texture_usage::storage_read);

        const auto visBufferInit = ctx.get_current_initializer(inVisibilityBuffer).value_or({});

        ctx.create(outRTAmbientOcclusion,
            {
                .width = visBufferInit.width,
                .height = visBufferInit.height,
                .format = gpu::image_format::r8_unorm,
            },
            texture_usage::storage_write);

        ctx.create(inOutHistory,
            {
                .width = visBufferInit.width,
                .height = visBufferInit.height,
                .format = gpu::image_format::r8_unorm,
                .isStable = true,
            },
            texture_usage::storage_read);

        ctx.create(inOutHistorySamplesCount,
            {
                .width = visBufferInit.width,
                .height = visBufferInit.height,
                .format = gpu::image_format::r8_uint,
                .isStable = true,
            },
            texture_usage::storage_write);

        ctx.acquire(inDisocclusionMask, texture_usage::storage_read);
        ctx.acquire(inMotionVectors, texture_usage::storage_read);

        ctx.acquire(inMeshDatabase, buffer_usage::storage_read);
        acquire_instance_tables(ctx, inInstanceTables, inInstanceBuffers, buffer_usage::storage_read);

        randomSeed = ctx.get_random_generator().generate();
    }

    void rtao::execute(const frame_graph_execute_context& ctx)
    {
        binding_table bindingTable;

        bindingTable.bind_buffers({
            {"b_CameraBuffer"_hsv, inCameraBuffer},
            {"b_InstanceTables"_hsv, inInstanceTables},
            {"b_MeshTables"_hsv, inMeshDatabase},
        });

        bindingTable.bind_textures({
            {"t_InVisibilityBuffer"_hsv, inVisibilityBuffer},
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

            ctx.push_constants(gpu::shader_stage::raygen, 0, as_bytes(span{&constants, 1}));

            ctx.trace_rays(resolution.x, resolution.y, 1);

            ctx.end_pass();
        }
    }
}