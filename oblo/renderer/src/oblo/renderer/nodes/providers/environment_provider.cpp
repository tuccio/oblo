#include <oblo/renderer/nodes/providers/environment_provider.hpp>

#include <oblo/renderer/graph/node_common.hpp>
#include <oblo/resource/resource_ptr.hpp>
#include <oblo/scene/resources/texture.hpp>

#include <algorithm>

namespace oblo
{
    namespace
    {
        struct skybox_settings_buffer
        {
            vec3 multiplier;
            h32<resident_texture> texture;
        };

        // Must match the layout of fog_settings in fog_common.slang (std140)
        struct fog_settings_buffer
        {
            vec3 scattering;
            f32 extinction;
            f32 heightFalloff;
            f32 baseHeight;
            f32 anisotropy;
            f32 maxDistance;
            u32 gridWidth;
            u32 gridHeight;
            u32 gridDepth;
            u32 _padding;
        };
    }

    void environment_provider::build(const frame_graph_build_context& ctx)
    {
        ctx.empty_pass();

        // Skybox
        const auto& texturePtr = ctx.access(inSkyboxResource);
        const auto& skyboxSettings = ctx.access(inSkyboxSettings);

        const skybox_settings_buffer skyboxContent{
            .multiplier = skyboxSettings.multiplier,
            .texture = ctx.load_resource(texturePtr),
        };

        ctx.create(outSkyboxSettingsBuffer,
            buffer_resource_initializer{
                .size = sizeof(skybox_settings_buffer),
                .data = as_bytes(span{&skyboxContent, 1}),
            },
            buffer_usage::uniform);

        // Fog
        const auto& fogSettings = ctx.access(inFogSettings);

        // The density is the extinction, scattering and absorption are derived from it
        const f32 absorption = fogSettings.absorption;
        const f32 scatteringFraction = 1.f / (1.f + absorption);

        const u32 gridWidth = std::clamp(fogSettings.gridWidth ? fogSettings.gridWidth : 160u, 16u, 512u);
        const u32 gridHeight = std::clamp(fogSettings.gridHeight ? fogSettings.gridHeight : 90u, 16u, 512u);
        const u32 gridDepth = std::clamp(fogSettings.gridDepth ? fogSettings.gridDepth : 128u, 16u, 256u);

        const fog_settings_buffer fogContent{
            .scattering = fogSettings.albedo * (fogSettings.density * scatteringFraction),
            .extinction = fogSettings.density,
            .heightFalloff = fogSettings.heightFalloff,
            .baseHeight = fogSettings.baseHeight,
            .anisotropy = fogSettings.anisotropy,
            .maxDistance = fogSettings.maxDistance,
            .gridWidth = gridWidth,
            .gridHeight = gridHeight,
            .gridDepth = gridDepth,
            ._padding = 0u,
        };

        ctx.create(outFogSettingsBuffer,
            buffer_resource_initializer{
                .size = sizeof(fog_settings_buffer),
                .data = as_bytes(span{&fogContent, 1}),
            },
            buffer_usage::uniform);
    }
}
