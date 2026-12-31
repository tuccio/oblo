#pragma once

#include <oblo/math/mat4.hpp>
#include <oblo/math/vec2u.hpp>
#include <oblo/renderer/data/camera_buffer.hpp>
#include <oblo/renderer/graph/forward.hpp>
#include <oblo/renderer/graph/pins.hpp>
#include <oblo/renderer/nrd/nrd_runner.hpp>

namespace oblo
{
    struct nrd_reblur_pathtracing
    {
        pin::data<vec2u> inResolution;
        pin::data<camera_buffer> inCamera;
        pin::data<f32> inSplitScreen;
        pin::data<bool> inEnableAntiFirefly;

        pin::texture inDiffRadianceHitDist;
        pin::texture inSpecRadianceHitDist;
        pin::texture inAlbedo;
        pin::texture inEmissive;
        pin::texture inViewZ;
        pin::texture inNormalRoughness;
        pin::texture inMotionVectors;

        pin::texture denoisedDiffRadiance;
        pin::texture denoisedSpecRadiance;
        pin::texture outShadedImage;

        h32<empty_pass_instance> denoisePassInstance;
        h32<compute_pass> compositePass;
        h32<compute_pass_instance> compositePassInstance;

        nrd_runner runner;

        mat4 prevView{};
        mat4 prevProjection{};
        bool hasPrevCamera{};

        void init(const frame_graph_init_context& ctx);
        void build(const frame_graph_build_context& ctx);
        void execute(const frame_graph_execute_context& ctx);
    };
}
