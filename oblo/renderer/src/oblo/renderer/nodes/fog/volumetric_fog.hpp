#pragma once

#include <oblo/renderer/data/fog_settings.hpp>
#include <oblo/renderer/graph/forward.hpp>
#include <oblo/renderer/graph/pins.hpp>

namespace oblo
{
    struct volumetric_fog_inject
    {
        pin::buffer inCameraBuffer;
        pin::buffer inTimeBuffer;
        pin::data<fog_settings> inFogSettings;
        pin::buffer inFogSettingsBuffer;
        pin::buffer inLightConfig;
        pin::buffer inLightBuffer;
        pin::buffer inSkyboxSettingsBuffer;
        pin::acceleration_structure inSceneTlas;

        pin::texture outScatteringVolume;

        h32<compute_pass> injectPass;
        h32<compute_pass_instance> passInstance;

        void init(const frame_graph_init_context& ctx);
        void build(const frame_graph_build_context& ctx);
        void execute(const frame_graph_execute_context& ctx);
    };

    struct volumetric_fog_integrate
    {
        pin::buffer inCameraBuffer;
        pin::data<fog_settings> inFogSettings;
        pin::buffer inFogSettingsBuffer;
        pin::texture inScatteringVolume;
        pin::texture outIntegratedVolume;

        h32<compute_pass> integratePass;
        h32<compute_pass_instance> passInstance;

        void init(const frame_graph_init_context& ctx);
        void build(const frame_graph_build_context& ctx);
        void execute(const frame_graph_execute_context& ctx);
    };

    struct volumetric_fog_composite
    {
        pin::buffer inCameraBuffer;
        pin::buffer inFogSettingsBuffer;
        pin::texture inDepthBuffer;
        pin::texture inIntegratedVolume;
        pin::texture inOutShadedImage;
        pin::texture outShadedImage;

        h32<compute_pass> compositePass;
        h32<compute_pass_instance> passInstance;

        void init(const frame_graph_init_context& ctx);
        void build(const frame_graph_build_context& ctx);
        void execute(const frame_graph_execute_context& ctx);
    };
}
