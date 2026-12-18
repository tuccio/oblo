#include <oblo/renderer/nodes/shadows/nrd_gbuffer_prep.hpp>

#include <oblo/core/utility.hpp>
#include <oblo/math/vec2u.hpp>
#include <oblo/renderer/draw/binding_table.hpp>
#include <oblo/renderer/draw/compute_pass_initializer.hpp>
#include <oblo/renderer/graph/node_common.hpp>

namespace oblo
{
    void nrd_gbuffer_prep::init(const frame_graph_init_context& ctx)
    {
        prepPass = ctx.register_compute_pass({
            .name = "NRD G-Buffer Prep",
            .shaderSourcePath = "./vulkan/shaders/shadows/nrd_gbuffer_prep.comp",
        });
    }

    void nrd_gbuffer_prep::build(const frame_graph_build_context& ctx)
    {
        prepPassInstance = ctx.compute_pass(prepPass, {});

        ctx.acquire(inVisibilityBuffer, texture_usage::storage_read);
        ctx.acquire(inCameraBuffer, buffer_usage::uniform);
        ctx.acquire(inMeshDatabase, buffer_usage::storage_read);

        acquire_instance_tables(ctx, inInstanceTables, inInstanceBuffers, buffer_usage::storage_read);

        const auto vbDesc = ctx.get_current_initializer(inVisibilityBuffer);
        vbDesc.assert_value();

        ctx.create(outViewZ,
            {
                .width = vbDesc->width,
                .height = vbDesc->height,
                .format = gpu::image_format::r16_sfloat,
            },
            texture_usage::storage_write);

        ctx.create(outNormalRoughness,
            {
                .width = vbDesc->width,
                .height = vbDesc->height,
                .format = gpu::image_format::a2b10g10r10_unorm_pack32,
            },
            texture_usage::storage_write);
    }

    void nrd_gbuffer_prep::execute(const frame_graph_execute_context& ctx)
    {
        if (const auto pass = ctx.begin_pass(prepPassInstance))
        {
            const vec2u resolution = ctx.get_resolution(inVisibilityBuffer);

            binding_table bindingTable;

            bindingTable.bind_buffers({
                {"b_InstanceTables"_hsv, inInstanceTables},
                {"b_MeshTables"_hsv, inMeshDatabase},
                {"b_CameraBuffer"_hsv, inCameraBuffer},
            });

            bindingTable.bind_textures({
                {"t_InVisibilityBuffer"_hsv, inVisibilityBuffer},
                {"t_OutViewZ"_hsv, outViewZ},
                {"t_OutNormalRoughness"_hsv, outNormalRoughness},
            });

            ctx.bind_descriptor_sets(bindingTable);

            ctx.dispatch_compute(round_up_div(resolution.x, 8u), round_up_div(resolution.y, 8u), 1);

            ctx.end_pass();
        }
    }
}
