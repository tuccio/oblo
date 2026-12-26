#include <oblo/renderer/nodes/utility/entity_picking.hpp>

#include <oblo/core/utility.hpp>
#include <oblo/math/vec2u.hpp>
#include <oblo/renderer/data/draw_buffer_data.hpp>
#include <oblo/renderer/data/picking_configuration.hpp>
#include <oblo/renderer/data/picking_result.hpp>
#include <oblo/renderer/draw/binding_table.hpp>
#include <oblo/renderer/draw/compute_pass_initializer.hpp>
#include <oblo/renderer/graph/node_common.hpp>

namespace oblo
{
    void entity_picking::init(const frame_graph_init_context& ctx)
    {
        pickingPass = ctx.register_compute_pass({
            .name = "Entity Picking Pass",
            .shaderSourcePath = "./vulkan/shaders/entity_picking/entity_picking.slang",
        });
    }

    void entity_picking::build(const frame_graph_build_context& ctx)
    {
        const auto picking = ctx.compute_pass(pickingPass, {});
        pickingPassInstance = picking.get();
        picking.acquire(inVisibilityBuffer, texture_usage::storage_read);

        picking.acquire(inCameraBuffer, buffer_usage::uniform);
        picking.acquire(inDepthBuffer, texture_usage::shader_read);
        picking.acquire(inGBuffer1, texture_usage::storage_read);

        picking.create(outPickingId,
            {
                .size = u32(sizeof(picking_result)),
            },
            buffer_usage::storage_write);

        acquire_instance_tables(ctx, picking, inInstanceTables, inInstanceBuffers, buffer_usage::storage_read);

        const auto download = ctx.transfer_pass();
        downloadInstance = download.get();
        download.acquire(outPickingId, buffer_usage::download);
    }

    void entity_picking::execute(const frame_graph_execute_context& ctx)
    {
        const auto& pickingConfiguration = ctx.access(inPickingConfiguration);

        binding_table bindingTable;

        bindingTable.bind_buffers({
            {"b_CameraBuffer"_hsv, inCameraBuffer},
            {"b_InstanceTables"_hsv, inInstanceTables},
            {"b_OutPickingResult"_hsv, outPickingId},
        });

        bindingTable.bind_textures({
            {"t_InVisibilityBuffer"_hsv, inVisibilityBuffer},
            {"t_InDepthBuffer"_hsv, inDepthBuffer},
            {"t_InGBuffer1"_hsv, inGBuffer1},
        });

        if (ctx.begin_pass(pickingPassInstance))
        {
            const vec2u screenPosition{
                u32(pickingConfiguration.coordinates.x + .5f),
                u32(pickingConfiguration.coordinates.y + .5f),
            };

            ctx.push_constants(gpu::shader_stage::compute, 0, as_bytes(span{&screenPosition, 1}));
            ctx.bind_descriptor_sets(bindingTable);

            ctx.dispatch_compute(1, 1, 1);

            ctx.end_pass();
        }
        else
        {
            return;
        }

        if (ctx.begin_pass(downloadInstance))
        {
            auto& pickingResult = ctx.access(outPickingResult);
            pickingResult = ctx.download(outPickingId);
            ctx.end_pass();
        }
    }
}
