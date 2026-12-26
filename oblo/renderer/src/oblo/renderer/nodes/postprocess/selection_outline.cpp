#include <oblo/renderer/nodes/postprocess/selection_outline.hpp>

#include <oblo/core/span.hpp>
#include <oblo/math/vec2u.hpp>
#include <oblo/renderer/draw/binding_table.hpp>
#include <oblo/renderer/draw/compute_pass_initializer.hpp>
#include <oblo/renderer/graph/node_common.hpp>

namespace oblo
{
    void selection_outline::init(const frame_graph_init_context& ctx)
    {
        outlinePass = ctx.register_compute_pass({
            .name = "Selection Outline Pass",
            .shaderSourcePath = "./vulkan/shaders/postprocess/selection_outline.slang",
        });
    }

    void selection_outline::build(const frame_graph_build_context& ctx)
    {
        const auto& selection = ctx.access(inSelectionConfiguration);

        uploadPassInstance = {};
        outlinePassInstance = {};

        ctx.reroute(inImage, outImage);

        if (selection.selectedEntityCount == 0)
        {
            return;
        }

        const auto uploadPass = ctx.transfer_pass();
        uploadPassInstance = uploadPass.get();
        uploadPass.create(selectedIdsBuffer,
            {
                .size = selection.selectedEntityCount * u32(sizeof(u32)),
            },
            buffer_usage::storage_upload);

        const auto pass = ctx.compute_pass(outlinePass, {});
        outlinePassInstance = pass.get();

        pass.acquire(outImage, texture_usage::storage_write);
        pass.acquire(inVisibilityBuffer, texture_usage::storage_read);
        pass.acquire(selectedIdsBuffer, buffer_usage::storage_read);
        acquire_instance_tables(ctx, pass, inInstanceTables, inInstanceBuffers, buffer_usage::storage_read);
    }

    void selection_outline::execute(const frame_graph_execute_context& ctx)
    {
        const auto& selection = ctx.access(inSelectionConfiguration);

        if (selection.selectedEntityCount == 0)
        {
            return;
        }

        if (uploadPassInstance && ctx.begin_pass(uploadPassInstance))
        {
            ctx.upload(selectedIdsBuffer, as_bytes(span{selection.selectedEntityIds, selection.selectedEntityCount}));
            ctx.end_pass();
        }

        binding_table bindingTable;

        bindingTable.bind_textures({
            {"t_InOutImage"_hsv, outImage},
            {"t_InVisibilityBuffer"_hsv, inVisibilityBuffer},
        });

        bindingTable.bind_buffers({
            {"b_SelectedEntityIds"_hsv, selectedIdsBuffer},
            {"b_InstanceTables"_hsv, inInstanceTables},
        });

        if (ctx.begin_pass(outlinePassInstance))
        {
            const vec2u resolution = ctx.get_resolution(outImage);
            const u32 selectedCount = selection.selectedEntityCount;

            ctx.bind_descriptor_sets(bindingTable);
            ctx.push_constants(gpu::shader_stage::compute, 0, as_bytes(span{&selectedCount, 1}));

            ctx.dispatch_compute(round_up_div(resolution.x, 8u), round_up_div(resolution.y, 8u), 1);

            ctx.end_pass();
        }
    }
}
