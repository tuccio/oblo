#pragma once

#include <oblo/core/span.hpp>
#include <oblo/math/vec2u.hpp>
#include <oblo/renderer/data/light_data.hpp>
#include <oblo/renderer/data/light_visibility_event.hpp>
#include <oblo/renderer/data/skybox_settings.hpp>
#include <oblo/renderer/data/visibility_debug_mode.hpp>
#include <oblo/renderer/draw/binding_table.hpp>
#include <oblo/renderer/graph/forward.hpp>
#include <oblo/renderer/graph/pins.hpp>
#include <oblo/renderer/nodes/providers/instance_table_node.hpp>

namespace oblo
{
    struct visibility_gbuffer
    {
        pin::data<vec2u> inResolution;

        pin::buffer inCameraBuffer;
        pin::buffer inMeshDatabase;

        pin::buffer inEntitySetBuffer;

        pin::texture inVisibilityBuffer;

        pin::buffer inInstanceTables;
        pin::data<instance_data_table_buffers_span> inInstanceBuffers;

        pin::texture outGBuffer0;
        pin::texture outGBuffer1;
        pin::texture outGBuffer2;
        pin::texture outMotionVectors;

        h32<compute_pass> gbufferPass;
        h32<compute_pass_instance> gbufferPassInstance;
        bool writeMotionVectors{false};

        void init(const frame_graph_init_context& ctx);

        void build(const frame_graph_build_context& ctx);

        void execute(const frame_graph_execute_context& ctx);
    };

    struct deferred_lighting
    {
        pin::data<vec2u> inResolution;
        pin::data<bool> inLayered;
        pin::data<bool> inSkyboxIBL;

        pin::data<span<const light_data>> inLights;

        pin::data_sink<light_visibility_event> inShadowSink;

        pin::buffer inCameraBuffer;
        pin::buffer inSkyboxSettingsBuffer;

        pin::buffer inLightBuffer;
        pin::buffer inLightConfig;

        pin::buffer inInstanceTables;
        pin::data<instance_data_table_buffers_span> inInstanceBuffers;
        pin::buffer inTileList;
        pin::buffer inIndirectArgs;
        pin::texture inVisibilityBuffer;

        pin::texture inGBuffer0;
        pin::texture inGBuffer1;
        pin::texture inGBuffer2;
        pin::texture inDepthBuffer;

        pin::texture inAmbientOcclusion;
        pin::texture inSurfelGI;
        pin::texture inReflections;
        pin::texture inShadedImage;
        pin::texture inDiffuseSSS;
        pin::texture outShadedImage;
        pin::texture outDiffuseSSS;

        pin::buffer outShadowMaps;

        h32<compute_pass> lightingPass;
        h32<compute_pass> lightingGIPass;
        h32<compute_pass_instance> lightingPassInstance;

        void init(const frame_graph_init_context& ctx);

        void build(const frame_graph_build_context& ctx);

        void execute(const frame_graph_execute_context& ctx);
    };

    // TODO: (#56) The standard layout requirement for nodes forces some copy paste.

    struct visibility_debug
    {
        pin::data<vec2u> inResolution;
        pin::data<visibility_debug_mode> inDebugMode;

        pin::buffer inCameraBuffer;

        pin::buffer inMeshDatabase;

        pin::buffer inInstanceTables;
        pin::data<instance_data_table_buffers_span> inInstanceBuffers;

        pin::texture inVisibilityBuffer;
        pin::texture outShadedImage;

        pin::texture inMotionVectors;

        struct debug_pass_table
        {
            h32<compute_pass> passes[u32(visibility_debug_mode::emissive) + 1];
        };

        debug_pass_table debugPasses;
        h32<compute_pass_instance> debugPassInstance;

        void init(const frame_graph_init_context& ctx);

        void build(const frame_graph_build_context& ctx);

        void execute(const frame_graph_execute_context& ctx);
    };
}