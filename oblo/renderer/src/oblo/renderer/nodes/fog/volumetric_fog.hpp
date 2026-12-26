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
        pin::buffer inFogVolumesBuffer;
        pin::buffer inLightConfig;
        pin::buffer inLightBuffer;
        pin::buffer inSkyboxSettingsBuffer;
        pin::texture inDepthBuffer;
        pin::acceleration_structure inSceneTlas;

        pin::data<bool> inSurfelGI;
        pin::data<bool> inShadows;
        pin::data<f32> inHistoryWeight;
        pin::buffer inSurfelsGrid;
        pin::buffer inSurfelsGridHeader;
        pin::buffer inSurfelsGridData;
        pin::buffer inSurfelsGridHashMap;
        pin::buffer inSurfelsData;
        pin::buffer inSurfelsLightingData;
        pin::buffer inOutSurfelsLastUsage;

        pin::texture outScatteringVolume;

        pin::texture historyVolume0;
        pin::texture historyVolume1;
        pin::texture prevHistoryPin{};
        pin::texture currHistoryPin{};
        u32 historyGridWidth{0};
        u32 historyGridHeight{0};
        u32 historyGridDepth{0};
        u8 outputIndex{0};
        bool historyValid{false};

        pin::buffer historyParamsBuffer{};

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
