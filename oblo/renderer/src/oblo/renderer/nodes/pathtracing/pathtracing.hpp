#pragma once

#include <oblo/math/vec2u.hpp>
#include <oblo/renderer/graph/forward.hpp>
#include <oblo/renderer/graph/pins.hpp>
#include <oblo/renderer/nodes/providers/instance_table_node.hpp>

namespace oblo
{
    struct pathtracing
    {
        pin::data<vec2u> inResolution;

        pin::buffer inCameraBuffer;

        pin::buffer inLightBuffer;
        pin::buffer inLightConfig;

        pin::buffer inSkyboxSettingsBuffer;

        pin::texture outDiffRadianceHitDist;
        pin::texture outSpecRadianceHitDist;
        pin::texture outAlbedo;
        pin::texture outEmissive;
        pin::texture outViewZ;
        pin::texture outNormalRoughness;

        h32<raytracing_pass> ptPass;
        h32<raytracing_pass_instance> ptPassInstance;

        pin::buffer inMeshDatabase;

        pin::texture inVisibilityBuffer;
        pin::buffer inEntitySetBuffer;
        pin::data<bool> inUseVisibilityBuffer;

        pin::buffer inInstanceTables;
        pin::data<instance_data_table_buffers_span> inInstanceBuffers;
        pin::acceleration_structure inSceneTlas;

        u32 randomSeed;

        void init(const frame_graph_init_context& context);

        void build(const frame_graph_build_context& builder);

        void execute(const frame_graph_execute_context& context);
    };
}