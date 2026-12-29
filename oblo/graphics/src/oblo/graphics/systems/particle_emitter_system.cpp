#include <oblo/graphics/systems/particle_emitter_system.hpp>

#include <oblo/core/service_registry.hpp>
#include <oblo/ecs/entity_registry.hpp>
#include <oblo/ecs/range.hpp>
#include <oblo/ecs/systems/system_update_context.hpp>
#include <oblo/graphics/components/particle_emitter_component.hpp>
#include <oblo/particles/particle_resources.hpp>
#include <oblo/resource/resource_ptr.hpp>
#include <oblo/resource/resource_registry.hpp>
#include <oblo/scene/components/global_transform_component.hpp>

namespace oblo
{
    void particle_emitter_system::first_update(const ecs::system_update_context& ctx)
    {
        m_sceneRenderer = ctx.services->find<scene_renderer>();
        OBLO_ASSERT(m_sceneRenderer);

        m_sceneRenderer->ensure_setup(*ctx.entities);

        m_resourceRegistry = ctx.services->find<const resource_registry>();
        OBLO_ASSERT(m_resourceRegistry);

        update(ctx);
    }

    void particle_emitter_system::update(const ecs::system_update_context& ctx)
    {
        m_emitters.clear();

        const f32 dt = to_f32_seconds(ctx.dt);

        for (auto&& chunk : ctx.entities->range<const particle_emitter_component, const global_transform_component>())
        {
            const span entities = chunk.get<ecs::entity>();
            const span emitters = chunk.get<const particle_emitter_component>();
            const span transforms = chunk.get<const global_transform_component>();

            for (usize i = 0; i < emitters.size(); ++i)
            {
                const particle_emitter_component& emitter = emitters[i];

                if (!emitter.system)
                {
                    continue;
                }

                resource_ptr sysPtr = m_resourceRegistry->get_resource(emitter.system);

                if (!sysPtr)
                {
                    continue;
                }

                sysPtr.load_start_async();
                if (!sysPtr.is_successfully_loaded() || sysPtr->desc.capacity == 0)
                {
                    continue;
                }

                resource_ptr spawnBlob = m_resourceRegistry->get_resource(sysPtr->vulkanSpirv.spawn);
                resource_ptr updateBlob = m_resourceRegistry->get_resource(sysPtr->vulkanSpirv.update);
                resource_ptr vertBlob = m_resourceRegistry->get_resource(sysPtr->vulkanSpirv.renderVert);
                resource_ptr fragBlob = m_resourceRegistry->get_resource(sysPtr->vulkanSpirv.renderFrag);

                if (!spawnBlob || !updateBlob || !vertBlob || !fragBlob)
                {
                    continue;
                }

                spawnBlob.load_start_async();
                updateBlob.load_start_async();
                vertBlob.load_start_async();
                fragBlob.load_start_async();

                if (!spawnBlob.is_successfully_loaded() || !updateBlob.is_successfully_loaded() ||
                    !vertBlob.is_successfully_loaded() || !fragBlob.is_successfully_loaded())
                {
                    continue;
                }

                auto& state = m_emitterStates[u64(entities[i].value)];
                state.system = std::move(sysPtr);
                state.spawnBlob = std::move(spawnBlob);
                state.updateBlob = std::move(updateBlob);
                state.vertBlob = std::move(vertBlob);
                state.fragBlob = std::move(fragBlob);

                const particle_emitter_settings settings{
                    .playing = emitter.playing,
                    .looping = emitter.looping,
                    .duration = emitter.duration,
                    .spawnRate = emitter.spawnRate,
                    .localSpace = emitter.localSpace,
                };

                const auto step = state.runtime.step(settings, state.system->desc.capacity, dt);
                const auto& col3 = transforms[i].localToWorld.columns[3];

                state.variables.clear();
                const auto& sysVars = state.system->variables;
                if (!sysVars.empty())
                {
                    state.variables.reserve(sysVars.size());
                    for (const auto& def : sysVars)
                    {
                        graph_input_value val = def.defaultValue;
                        for (const auto& ov : emitter.variables)
                        {
                            if (ov.id == def.id)
                            {
                                val = ov.value;
                                break;
                            }
                        }
                        state.variables.push_back({val.data[0], val.data[1], val.data[2], val.data[3]});
                    }
                }

                m_emitters.push_back({
                    .entityId = entities[i].value,
                    .position = {col3.x, col3.y, col3.z},
                    .deltaTime = dt,
                    .totalTime = step.totalTime,
                    .capacity = state.system->desc.capacity,
                    .spawnCount = step.spawnCount,
                    .shape = u32(state.system->desc.shape),
                    .alignment = u32(state.system->desc.alignment),
                    .stretchFactor = state.system->desc.stretchFactor,
                    .softFadeDistance = state.system->desc.softFadeDistance,
                    .additive = state.system->desc.blendMode == particle_blend_mode::additive,
                    .emitLightIntoFog = state.system->desc.emitLightIntoFog,
                    .spawnSpirv = state.spawnBlob->data,
                    .updateSpirv = state.updateBlob->data,
                    .renderVertSpirv = state.vertBlob->data,
                    .renderFragSpirv = state.fragBlob->data,
                    .variables = state.variables,
                });
            }
        }

        m_sceneRenderer->setup_particle_emitters(m_emitters);
    }
}
