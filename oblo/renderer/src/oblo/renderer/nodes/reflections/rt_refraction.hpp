#pragma once

#include <oblo/math/vec2u.hpp>
#include <oblo/renderer/graph/forward.hpp>
#include <oblo/renderer/graph/pins.hpp>
#include <oblo/renderer/nodes/providers/instance_table_node.hpp>

namespace oblo
{
    struct rt_refraction
    {
        pin::data<vec2u> inResolution;
        pin::data<bool> inEnabled;
        pin::data<bool> inDispersion;
        pin::data<bool> inSurfelGI;

        pin::buffer inCameraBuffer;
        pin::buffer inLightConfig;
        pin::buffer inLightBuffer;
        pin::buffer inSkyboxSettingsBuffer;
        pin::buffer inMeshDatabase;
        pin::buffer inInstanceTables;
        pin::data<instance_data_table_buffers_span> inInstanceBuffers;
        pin::buffer inTileList;
        pin::buffer inIndirectArgs;
        pin::acceleration_structure inSceneTlas;

        pin::buffer inSurfelsGrid;
        pin::buffer inSurfelsGridHeader;
        pin::buffer inSurfelsGridData;
        pin::buffer inSurfelsGridHashMap;
        pin::buffer inSurfelsData;
        pin::buffer inSurfelsLightingData;
        pin::buffer inOutSurfelsLastUsage;

        pin::texture inDepthBuffer;
        pin::texture inGBuffer1;
        pin::texture inVisibilityBuffer;
        pin::texture inOutShadedImage;

        pin::texture outShadedImage;

        h32<compute_pass> refractPass;
        h32<compute_pass_instance> passInstance;

        void init(const frame_graph_init_context& ctx);
        void build(const frame_graph_build_context& ctx);
        void execute(const frame_graph_execute_context& ctx);
    };
}
