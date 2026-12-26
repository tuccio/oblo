#include <oblo/graphics/systems/environment_system.hpp>

#include <oblo/core/pair.hpp>
#include <oblo/core/service_registry.hpp>
#include <oblo/ecs/entity_registry.hpp>
#include <oblo/ecs/range.hpp>
#include <oblo/ecs/systems/system_update_context.hpp>
#include <oblo/graphics/components/fog_component.hpp>
#include <oblo/graphics/components/fog_volume_component.hpp>
#include <oblo/graphics/components/skybox_component.hpp>
#include <oblo/graphics/services/scene_renderer.hpp>
#include <oblo/math/transform.hpp>
#include <oblo/renderer/data/fog_settings.hpp>
#include <oblo/renderer/data/fog_volume_data.hpp>
#include <oblo/renderer/data/skybox_settings.hpp>
#include <oblo/resource/resource_ptr.hpp>
#include <oblo/resource/resource_registry.hpp>
#include <oblo/scene/components/global_transform_component.hpp>

namespace oblo
{
    namespace
    {
        const skybox_component* find_skybox(ecs::entity_registry& reg)
        {
            for (auto&& chunk : reg.range<const skybox_component>())
            {
                for (const auto& skybox : chunk.get<const skybox_component>())
                {
                    if (skybox.texture)
                    {
                        return &skybox;
                    }
                }
            }

            return nullptr;
        }

        pair<const fog_component*, f32> find_fog(ecs::entity_registry& reg)
        {
            for (auto&& chunk : reg.range<const fog_component>())
            {
                const auto fogs = chunk.get<const fog_component>();
                const auto transforms = chunk.try_get<const global_transform_component>();

                if (!fogs.empty())
                {
                    const f32 baseHeight = !transforms.empty() ? transforms[0].localToWorld.columns[3].y : 0.f;
                    return {&fogs[0], baseHeight};
                }
            }

            return {nullptr, 0.f};
        }
    }

    void environment_system::first_update(const ecs::system_update_context& ctx)
    {
        m_sceneRenderer = ctx.services->find<scene_renderer>();
        OBLO_ASSERT(m_sceneRenderer);

        m_sceneRenderer->ensure_setup(*ctx.entities);

        m_resourceRegistry = ctx.services->find<const resource_registry>();
        OBLO_ASSERT(m_resourceRegistry);

        update(ctx);
    }

    void environment_system::update(const ecs::system_update_context& ctx)
    {
        if (const auto* skybox = find_skybox(*ctx.entities))
        {
            const auto skyboxPtr = m_resourceRegistry->get_resource(skybox->texture.id).as<texture>();

            m_sceneRenderer->setup_skybox(skyboxPtr,
                {
                    .multiplier = skybox->tint * skybox->multiplier,
                });
        }

        // Unlike the skybox, we always set the fog, so that removing the component disables it (density = 0)
        fog_settings fog{};

        if (const auto [fogComponent, baseHeight] = find_fog(*ctx.entities); fogComponent)
        {
            fog = {
                .albedo = fogComponent->albedo,
                .density = fogComponent->density,
                .absorption = fogComponent->absorption,
                .heightFalloff = fogComponent->heightFalloff,
                .baseHeight = baseHeight,
                .anisotropy = fogComponent->anisotropy,
                .maxDistance = fogComponent->maxDistance,
                .gridWidth = fogComponent->grid.x,
                .gridHeight = fogComponent->grid.y,
                .gridDepth = fogComponent->grid.z,
            };
        }

        m_sceneRenderer->setup_fog(fog);

        m_fogVolumes.clear();

        for (auto&& chunk : ctx.entities->range<const fog_volume_component, const global_transform_component>())
        {
            const auto volumes = chunk.get<const fog_volume_component>();
            const auto transforms = chunk.get<const global_transform_component>();

            for (usize i = 0; i < volumes.size(); ++i)
            {
                const auto& vol = volumes[i];
                if (vol.density <= 0.f)
                {
                    continue;
                }

                const auto invTransform = inverse(transforms[i].localToWorld);
                if (!invTransform)
                {
                    continue;
                }

                const f32 scatteringFraction = 1.f / (1.f + std::max(vol.absorption, 0.f));

                m_fogVolumes.push_back({
                    .worldToLocal = *invTransform,
                    .scattering = vol.albedo * (vol.density * scatteringFraction),
                    .extinction = vol.density,
                    .edgeFalloff = vol.edgeFalloff,
                    .shape = static_cast<u32>(vol.shape),
                    ._padding = {},
                });
            }
        }

        m_sceneRenderer->setup_fog_volumes(m_fogVolumes);
    }
}
