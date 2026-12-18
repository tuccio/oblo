#pragma once

#include <oblo/core/handle.hpp>
#include <oblo/renderer/graph/forward.hpp>
#include <oblo/renderer/graph/pins.hpp>
#include <oblo/renderer/nodes/providers/instance_table_node.hpp>

namespace oblo
{
    struct nrd_gbuffer_prep
    {
        pin::texture inVisibilityBuffer;
        pin::buffer inCameraBuffer;
        pin::buffer inMeshDatabase;
        pin::buffer inInstanceTables;
        pin::data<instance_data_table_buffers_span> inInstanceBuffers;

        pin::texture outViewZ;
        pin::texture outNormalRoughness;

        h32<compute_pass> prepPass;
        h32<compute_pass_instance> prepPassInstance;

        void init(const frame_graph_init_context& ctx);
        void build(const frame_graph_build_context& ctx);
        void execute(const frame_graph_execute_context& ctx);
    };
}
