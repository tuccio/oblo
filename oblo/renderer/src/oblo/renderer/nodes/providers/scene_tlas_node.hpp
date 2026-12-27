#pragma once

#include <oblo/renderer/data/render_world.hpp>
#include <oblo/renderer/graph/forward.hpp>
#include <oblo/renderer/graph/pins.hpp>

namespace oblo
{
    class frame_allocator;

    struct scene_tlas_node
    {
        pin::data<render_world> inRenderWorld;
        pin::acceleration_structure outSceneTlas;

        h32<transfer_pass_instance> buildPass;
        frame_allocator* frameAllocator{};

        void build(const frame_graph_build_context& ctx);
        void execute(const frame_graph_execute_context& ctx);
    };
}
