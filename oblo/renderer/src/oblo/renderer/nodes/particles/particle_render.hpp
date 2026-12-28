#pragma once

#include <oblo/renderer/graph/forward.hpp>
#include <oblo/renderer/graph/pins.hpp>
#include <oblo/renderer/nodes/particles/particle_types_gpu.hpp>

namespace oblo
{
    struct particle_render
    {
        pin::buffer inCameraBuffer;
        pin::texture inDepthBuffer;
        pin::texture inOutShadedImage;
        pin::texture outShadedImage;
        pin::data<span<const particle_emitter_render_item>> inEmitters;

        h32<render_pass> renderPass;
        dynamic_array<h32<render_pass_instance>> passInstances;

        void init(const frame_graph_init_context& ctx);
        void build(const frame_graph_build_context& ctx);
        void execute(const frame_graph_execute_context& ctx);
    };
}
