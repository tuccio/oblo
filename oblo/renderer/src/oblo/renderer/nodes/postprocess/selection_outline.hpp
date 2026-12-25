#pragma once

#include <oblo/renderer/data/selection_configuration.hpp>
#include <oblo/renderer/graph/forward.hpp>
#include <oblo/renderer/graph/pins.hpp>
#include <oblo/renderer/nodes/providers/instance_table_node.hpp>

namespace oblo
{
    struct selection_outline
    {
        pin::texture inImage;
        pin::texture inVisibilityBuffer;
        pin::buffer inInstanceTables;
        pin::data<instance_data_table_buffers_span> inInstanceBuffers;
        pin::data<selection_configuration> inSelectionConfiguration;

        pin::texture outImage;

        pin::buffer selectedIdsBuffer;

        h32<transfer_pass_instance> uploadPassInstance;
        h32<compute_pass> outlinePass;
        h32<compute_pass_instance> outlinePassInstance;

        void init(const frame_graph_init_context& ctx);
        void build(const frame_graph_build_context& ctx);
        void execute(const frame_graph_execute_context& ctx);
    };
}
