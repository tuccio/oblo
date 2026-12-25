#pragma once

#include <oblo/core/handle.hpp>
#include <oblo/renderer/graph/forward.hpp>
#include <oblo/renderer/graph/pins.hpp>
#include <oblo/renderer/nodes/providers/instance_table_node.hpp>

namespace oblo
{
    struct nrd_gbuffer_prep
    {
        pin::texture inDepthBuffer;
        pin::texture inGBuffer1;
        pin::texture inVisibilityBuffer;
        pin::texture inMotionVectors;
        pin::buffer inCameraBuffer;
        pin::buffer inInstanceTables;
        pin::data<instance_data_table_buffers_span> inInstanceBuffers;
        pin::data<bool> inHalfRes;

        pin::texture outViewZ;
        pin::texture outNormalRoughness;
        pin::texture outHalfViewZ;
        pin::texture outHalfNormalRoughness;
        pin::texture outHalfMotionVectors;

        h32<compute_pass> prepPass;
        h32<compute_pass_instance> prepPassInstance;

        bool writeViewZ{};
        bool writeNormalRoughness{};
        bool writeHalfViewZ{};
        bool writeHalfNormalRoughness{};
        bool writeHalfMotionVectors{};

        void init(const frame_graph_init_context& ctx);
        void build(const frame_graph_build_context& ctx);
        void execute(const frame_graph_execute_context& ctx);
    };
}
