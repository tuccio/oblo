#include <oblo/renderer/nodes/providers/scene_tlas_node.hpp>

#include <oblo/renderer/draw/draw_registry.hpp>
#include <oblo/renderer/graph/node_common.hpp>

namespace oblo
{
    void scene_tlas_node::build(const frame_graph_build_context& ctx)
    {
        if (!ctx.is_raytracing_enabled())
        {
            buildPass = {};
            return;
        }

        buildPass = ctx.transfer_pass().get();
        frameAllocator = &ctx.get_frame_allocator();

        auto& drawRegistry = *ctx.access(inRenderWorld).drawRegistry;
        drawRegistry.prepare_raytracing_structures(*frameAllocator);

        ctx.register_acceleration_structure(outSceneTlas, drawRegistry.get_tlas());
    }

    void scene_tlas_node::execute(const frame_graph_execute_context& ctx)
    {
        if (buildPass && ctx.begin_pass(buildPass))
        {
            auto& drawRegistry = *ctx.access(inRenderWorld).drawRegistry;
            drawRegistry.build_raytracing_structures(*frameAllocator, ctx.get_command_buffer());

            ctx.end_pass();
        }
    }
}
