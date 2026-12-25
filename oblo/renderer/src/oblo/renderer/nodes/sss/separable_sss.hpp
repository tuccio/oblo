#pragma once

#include <oblo/math/vec2u.hpp>
#include <oblo/renderer/graph/forward.hpp>
#include <oblo/renderer/graph/pins.hpp>
#include <oblo/renderer/nodes/providers/instance_table_node.hpp>

namespace oblo
{
    struct separable_sss
    {
        pin::data<vec2u> inResolution;
        pin::data<bool> inEnabled;
        pin::data<bool> inHorizontal;

        pin::buffer inCameraBuffer;
        pin::buffer inInstanceTables;
        pin::data<instance_data_table_buffers_span> inInstanceBuffers;
        pin::buffer inTileList;
        pin::buffer inIndirectArgs;

        pin::texture inDepthBuffer;
        pin::texture inVisibilityBuffer;
        pin::texture inDiffuseSSS;
        pin::texture inOutShadedImage;

        pin::texture outDiffuseSSS;
        pin::texture outShadedImage;

        h32<compute_pass> sssPass;
        h32<compute_pass_instance> passInstance;
        bool isHorizontal{};

        void init(const frame_graph_init_context& ctx);
        void build(const frame_graph_build_context& ctx);
        void execute(const frame_graph_execute_context& ctx);
    };
}
