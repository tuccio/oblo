#pragma once

#include <oblo/math/vec2u.hpp>
#include <oblo/renderer/graph/forward.hpp>
#include <oblo/renderer/graph/pins.hpp>

namespace oblo
{
    struct surfel_gi
    {
        pin::data<vec2u> inResolution;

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
}
