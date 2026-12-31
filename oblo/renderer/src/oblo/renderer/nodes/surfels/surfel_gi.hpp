#pragma once

#include <oblo/math/mat4.hpp>
#include <oblo/math/vec2u.hpp>
#include <oblo/renderer/data/camera_buffer.hpp>
#include <oblo/renderer/graph/forward.hpp>
#include <oblo/renderer/graph/pins.hpp>
#include <oblo/renderer/nrd/nrd_runner.hpp>

namespace oblo
{
    struct surfel_gi
    {
        pin::data<vec2u> inResolution;
        pin::data<bool> inHalfRes;

        pin::buffer inCameraBuffer;
        pin::texture inDepthBuffer;
        pin::texture inGBuffer1;

        pin::buffer inSurfelsGrid;
        pin::buffer inSurfelsGridHeader;
        pin::buffer inSurfelsGridData;
        pin::buffer inSurfelsGridHashMap;
        pin::buffer inSurfelsData;
        pin::buffer inSurfelsLightingData;
        pin::buffer inOutSurfelsLastUsage;

        // Forwarded for debug views
        pin::buffer inSurfelsLightEstimatorData;

        pin::texture outSurfelGI;

        h32<compute_pass> giPass;
        h32<compute_pass_instance> giPassInstance;

        void init(const frame_graph_init_context& ctx);

        void build(const frame_graph_build_context& ctx);

        void execute(const frame_graph_execute_context& ctx);
    };

    struct nrd_reblur_surfels
    {
        pin::data<vec2u> inResolution;
        pin::data<camera_buffer> inCamera;
        pin::data<bool> inEnabled;
        pin::data<bool> inHalfRes;

        pin::texture inSurfelGI;
        pin::texture inViewZ;
        pin::texture inNormalRoughness;
        pin::texture inMotionVectors;

        pin::texture packedRadianceHitDist;
        pin::texture denoisedRadiance;

        pin::texture outSurfelGI;
        pin::texture outValidation;

        h32<compute_pass> packPass;
        h32<compute_pass> unpackPass;
        h32<compute_pass_instance> packPassInstance;
        h32<empty_pass_instance> denoisePassInstance;
        h32<compute_pass_instance> unpackPassInstance;

        nrd_runner runner;
        mat4 prevView{};
        mat4 prevProjection{};
        bool hasPrevCamera{};

        void init(const frame_graph_init_context& ctx);
        void build(const frame_graph_build_context& ctx);
        void execute(const frame_graph_execute_context& ctx);
    };

    struct nrd_reblur_surfels_specular
    {
        pin::data<vec2u> inResolution;
        pin::data<camera_buffer> inCamera;
        pin::data<bool> inGIDenoiseEnabled;
        pin::data<bool> inHalfRes;
        pin::data<bool> inEnableAntiFirefly;

        pin::texture inSurfelGI;
        pin::texture inReflections;
        pin::texture inViewZ;
        pin::texture inNormalRoughness;
        pin::texture inMotionVectors;
        pin::texture inHalfViewZ;
        pin::texture inHalfNormalRoughness;
        pin::texture inHalfMotionVectors;

        pin::texture packedRadianceHitDist;
        pin::texture denoisedDiffRadiance;

        pin::texture outSurfelGI;
        pin::texture outReflections;
        pin::texture outValidation;

        h32<compute_pass> packPass;
        h32<compute_pass> unpackPass;
        h32<compute_pass_instance> packPassInstance;
        h32<empty_pass_instance> denoisePassInstance;
        h32<compute_pass_instance> unpackPassInstance;

        nrd_runner runner;
        mat4 prevView{};
        mat4 prevProjection{};
        bool hasPrevCamera{};

        void init(const frame_graph_init_context& ctx);
        void build(const frame_graph_build_context& ctx);
        void execute(const frame_graph_execute_context& ctx);
    };
}
