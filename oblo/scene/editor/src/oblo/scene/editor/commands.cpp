#include <oblo/scene/editor/commands.hpp>

#include <oblo/core/service_registry.hpp>
#include <oblo/core/string/fixed_string.hpp>
#include <oblo/editor/services/registered_commands.hpp>
#include <oblo/graphics/components/light_component.hpp>
#include <oblo/graphics/components/fog_component.hpp>
#include <oblo/graphics/components/fog_volume_component.hpp>
#include <oblo/graphics/components/skybox_component.hpp>
#include <oblo/math/quaternion.hpp>
#include <oblo/math/vec3.hpp>
#include <oblo/scene/utility/ecs_utility.hpp>

#include <IconsFontAwesome6.h>

namespace oblo
{
    namespace
    {
        template <typename T, typename Init, fixed_string Name>
        ecs::entity spawn_entity(ecs::entity_registry& reg)
        {
            constexpr char prefix[] = "New ";
            char buf[Name.size() + sizeof(prefix)];

            std::memcpy(buf, prefix, sizeof(prefix));
            std::memcpy(buf + sizeof(prefix) - 1, Name.data(), Name.size());

            buf[sizeof(prefix) + Name.size() - 1] = '\0';

            const auto e =
                ecs_utility::create_named_physical_entity<T>(reg, buf, {}, vec3{}, quaternion{}, vec3::splat(1.f));

            Init{}(reg, e);

            return e;
        }

        template <typename T, typename Init, fixed_string Name>
        editor::spawn_entity_command make_spawn_command(const char* icon)
        {
            return editor::spawn_entity_command{
                editor::command{
                    .icon = icon,
                    .name = Name.string,
                },
                &spawn_entity<T, Init, Name>,
            };
        }

        light_component& init_light_common(ecs::entity_registry& reg, ecs::entity e)
        {
            auto& light = reg.get<light_component>(e);

            light.color = vec3::splat(1.f);
            light.radius = 20.f;
            light.intensity = 5.f;

            light.isShadowCaster = false;
            light.hardShadows = false;
            light.shadowBias = .025f;
            light.shadowPunctualRadius = .15f;
            light.shadowDepthSigma = 1e-2f;

            light.shadowTemporalAccumulationFactor = .98f;
            light.shadowMeanFilterSize = 17;
            light.shadowMeanFilterSigma = 1.f;

            light.spotInnerAngle = 30_deg;
            light.spotOuterAngle = 60_deg;

            return light;
        };
    }

    void fill_spawn_commands(service_registry& registry)
    {
        using PointLightInit = decltype(
            [](ecs::entity_registry& reg, ecs::entity e) {
                auto& light = init_light_common(reg, e);
                light.type = light_type::point;
            }
        );

        using SpotLightInit = decltype(
            [](ecs::entity_registry& reg, ecs::entity e) {
                auto& light = init_light_common(reg, e);
                light.type = light_type::spot;
            }
        );

        using DirectionalLightInit = decltype(
            [](ecs::entity_registry& reg, ecs::entity e) {
                auto& light = init_light_common(reg, e);
                light.type = light_type::directional;
                light.intensity = 50.f;
                light.isShadowCaster = true;
                light.shadowPunctualRadius = 100.f;
            }
        );

        using SkyboxInit = decltype([](ecs::entity_registry& reg, ecs::entity e) { auto& skybox = reg.get<skybox_component>(e); skybox.tint = vec3::splat(1.f); skybox.multiplier = 1.f; } );

        using FogInit = decltype(
            [](ecs::entity_registry& reg, ecs::entity e)
            {
                auto& fog = reg.get<fog_component>(e);
                fog.albedo = vec3::splat(1.f);
                fog.density = .02f;
                fog.absorption = 0.f;
                fog.heightFalloff = .1f;
                fog.anisotropy = .3f;
                fog.maxDistance = 100.f;
                fog.grid = {160u, 90u, 128u};
            }
        );

        using FogVolumeInit = decltype(
            [](ecs::entity_registry& reg, ecs::entity e)
            {
                auto& vol = reg.get<fog_volume_component>(e);
                vol.albedo = vec3::splat(1.f);
                vol.density = .2f;
                vol.absorption = 0.f;
                vol.edgeFalloff = .3f;
                vol.shape = fog_volume_shape::box;
            }
        );

        auto* commands = registry.find<editor::registered_commands>();

        if (!commands)
        {
            return;
        }

        commands->spawnEntityCommands.push_back(
            make_spawn_command<light_component, PointLightInit, "Point Light">(ICON_FA_LIGHTBULB));

        commands->spawnEntityCommands.push_back(
            make_spawn_command<light_component, SpotLightInit, "Spot Light">(ICON_FA_VOLUME_OFF));

        commands->spawnEntityCommands.push_back(
            make_spawn_command<light_component, DirectionalLightInit, "Directional Light">(ICON_FA_SUN));

        commands->spawnEntityCommands.push_back(
            make_spawn_command<skybox_component, SkyboxInit, "Skybox">(ICON_FA_CLOUD_MOON));

        commands->spawnEntityCommands.push_back(
            make_spawn_command<fog_component, FogInit, "Fog">(ICON_FA_CLOUD));

        commands->spawnEntityCommands.push_back(
            make_spawn_command<fog_volume_component, FogVolumeInit, "Fog Volume">(ICON_FA_CLOUD));
    }
}