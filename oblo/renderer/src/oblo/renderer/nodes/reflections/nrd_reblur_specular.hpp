#pragma once

#include <oblo/math/mat4.hpp>
#include <oblo/math/vec2u.hpp>
#include <oblo/renderer/data/camera_buffer.hpp>
#include <oblo/renderer/graph/forward.hpp>
#include <oblo/renderer/graph/pins.hpp>
#include <oblo/renderer/nrd/nrd_runner.hpp>

namespace oblo
{
    struct nrd_reblur_specular
    {
        pin::data<vec2u> inResolution;
        pin::data<camera_buffer> inCamera;
        pin::data<bool> inHalfRes;
        pin::data<bool> inEnableAntiFirefly;

        pin::texture inReflections;
        pin::texture inViewZ;
        pin::texture inNormalRoughness;
        pin::texture inMotionVectors;
        pin::texture inHalfViewZ;
        pin::texture inHalfNormalRoughness;
        pin::texture inHalfMotionVectors;

        pin::texture outReflections;

        h32<empty_pass_instance> passInstance;
        nrd_runner runner;

        mat4 prevView{};
        mat4 prevProjection{};
        bool hasPrevCamera{};

        void init(const frame_graph_init_context& ctx);
        void build(const frame_graph_build_context& ctx);
        void execute(const frame_graph_execute_context& ctx);
    };
}
