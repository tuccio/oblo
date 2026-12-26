#pragma once

#include <oblo/core/span.hpp>
#include <oblo/renderer/data/fog_settings.hpp>
#include <oblo/renderer/data/light_data.hpp>
#include <oblo/renderer/graph/forward.hpp>
#include <oblo/renderer/graph/pins.hpp>

namespace oblo
{
    struct view_light_data_provider
    {
        pin::data<span<const light_data>> inLights;
        pin::data<fog_settings> inFogSettings;
        pin::buffer inSkyboxSettingsBuffer;
        pin::buffer inFogSettingsBuffer;
        pin::buffer inFogVolumesBuffer;

        pin::buffer inLightBuffer;
        pin::buffer inLightConfig;
    };
}