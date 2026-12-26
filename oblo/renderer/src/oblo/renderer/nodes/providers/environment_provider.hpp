#pragma once

#include <oblo/core/span.hpp>
#include <oblo/renderer/data/fog_settings.hpp>
#include <oblo/renderer/data/fog_volume_data.hpp>
#include <oblo/renderer/data/skybox_settings.hpp>
#include <oblo/renderer/graph/forward.hpp>
#include <oblo/renderer/graph/pins.hpp>
#include <oblo/resource/resource_ptr.hpp>

namespace oblo
{
    class texture;
}

namespace oblo
{
    struct environment_provider
    {
        pin::data<resource_ptr<oblo::texture>> inSkyboxResource;
        pin::data<skybox_settings> inSkyboxSettings;
        pin::data<fog_settings> inFogSettings;
        pin::data<span<const fog_volume_data>> inFogVolumes;

        pin::buffer outSkyboxSettingsBuffer;
        pin::buffer outFogSettingsBuffer;
        pin::buffer outFogVolumesBuffer;

        void build(const frame_graph_build_context& ctx);
    };
}
