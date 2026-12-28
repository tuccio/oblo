#pragma once

#include <oblo/math/vec2u.hpp>
#include <oblo/renderer/data/camera_buffer.hpp>
#include <oblo/renderer/graph/forward.hpp>
#include <oblo/renderer/graph/pins.hpp>

namespace oblo
{
    struct particle_preview_setup
    {
        pin::data<vec2u> inResolution;
        pin::data<camera_buffer> inCameraBuffer;
        pin::buffer outCameraBuffer;
        pin::texture outColor;
        pin::texture outDepth;

        h32<transfer_pass_instance> clearPassInstance;

        void init(const frame_graph_init_context& ctx);
        void build(const frame_graph_build_context& ctx);
        void execute(const frame_graph_execute_context& ctx);
    };
}
