#pragma once

#include <oblo/math/vec2u.hpp>
#include <oblo/renderer/graph/forward.hpp>
#include <oblo/renderer/graph/pins.hpp>
#include <oblo/renderer/nodes/providers/instance_table_node.hpp>

namespace oblo
{
    struct material_classify
    {
        static constexpr u64 kOffsetStandard = 0;
        static constexpr u64 kOffsetLayered = 12;
        static constexpr u64 kOffsetSSS = 24;
        static constexpr u64 kOffsetGlass = 36;
        static constexpr u64 kOffsetCoat = 48;

        pin::data<vec2u> inResolution;

        pin::buffer inInstanceTables;
        pin::data<instance_data_table_buffers_span> inInstanceBuffers;
        pin::texture inVisibilityBuffer;

        pin::buffer outIndirectArgs;
        pin::buffer outStandardTiles;
        pin::buffer outLayeredTiles;
        pin::buffer outSSSTiles;
        pin::buffer outGlassTiles;
        pin::buffer outCoatTiles;

        h32<compute_pass> classifyPass;
        h32<compute_pass_instance> passInstance;

        void init(const frame_graph_init_context& ctx);
        void build(const frame_graph_build_context& ctx);
        void execute(const frame_graph_execute_context& ctx);
    };
}
