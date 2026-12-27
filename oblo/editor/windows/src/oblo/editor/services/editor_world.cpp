#include <oblo/editor/services/editor_world.hpp>

#include <oblo/core/service_registry.hpp>
#include <oblo/runtime/game_ui.hpp>

namespace oblo::editor
{
    void editor_world::switch_world(ecs::entity_registry& entityRegistry, const service_registry& services)
    {
        m_worldSwitchSubscribers.dispatch();

        m_entityRegistry = &entityRegistry;
        m_sceneRenderer = services.find<scene_renderer>();
        m_gameUiOverlay = services.find<game_ui_overlay>();

        m_selectedEntities.clear();
        m_selectedEntities.push_refresh_event();
    }

    void editor_world::detach_world()
    {
        m_worldSwitchSubscribers.dispatch();

        m_entityRegistry = nullptr;
        m_sceneRenderer = nullptr;
        m_gameUiOverlay = nullptr;

        m_selectedEntities.clear();
        m_selectedEntities.push_refresh_event();
    }

    const uuid& editor_world::get_scene_id() const
    {
        return m_sceneId;
    }

    void editor_world::set_scene_id(const uuid& sceneId)
    {
        m_sceneId = sceneId;
    }

    u32 editor_world::acquire_viewport_slot()
    {
        for (usize i = 0; i < m_viewportSlots.size(); ++i)
        {
            if (!m_viewportSlots[i])
            {
                m_viewportSlots[i] = true;
                return u32(i);
            }
        }

        const u32 slot = u32(m_viewportSlots.size());
        m_viewportSlots.push_back(true);
        return slot;
    }

    void editor_world::release_viewport_slot(u32 slot)
    {
        if (slot < m_viewportSlots.size())
        {
            m_viewportSlots[slot] = false;
        }
    }

    u32 editor_world::get_active_viewport_count() const
    {
        u32 count = 0;
        for (const bool active : m_viewportSlots)
        {
            if (active)
            {
                ++count;
            }
        }
        return count;
    }

    ecs::entity_registry* editor_world::get_entity_registry() const
    {
        return m_entityRegistry;
    }

    scene_renderer* editor_world::get_scene_renderer() const
    {
        return m_sceneRenderer;
    }

    game_ui_overlay* editor_world::get_game_ui_overlay() const
    {
        return m_gameUiOverlay;
    }

    const selected_entities* editor_world::get_selected_entities() const
    {
        return &m_selectedEntities;
    }

    selected_entities* editor_world::get_selected_entities()
    {
        return &m_selectedEntities;
    }

    const time_stats& editor_world::get_time_stats() const
    {
        return m_timeStats;
    }

    void editor_world::set_time_stats(const time_stats& timeStats)
    {
        m_timeStats = timeStats;
    }

    void editor_world::set_viewport_input_transform(const viewport_input_transform& transform)
    {
        m_viewportInputTransform = transform;
    }

    const editor_world::viewport_input_transform& editor_world::get_viewport_input_transform() const
    {
        return m_viewportInputTransform;
    }

    bool editor_world::is_playing() const
    {
        return m_isPlaying;
    }

    void editor_world::set_playing(bool playing)
    {
        m_isPlaying = playing;
    }

    void editor_world::request_play()
    {
        m_playRequested = true;
        m_stopRequested = false;
    }

    void editor_world::request_stop()
    {
        m_stopRequested = true;
        m_playRequested = false;
    }

    bool editor_world::consume_play_request()
    {
        const bool requested = m_playRequested;
        m_playRequested = false;
        return requested;
    }

    bool editor_world::consume_stop_request()
    {
        const bool requested = m_stopRequested;
        m_stopRequested = false;
        return requested;
    }

    h32<editor_world_switch> editor_world::register_world_switch_callback(std::function<void()> cb)
    {
        return m_worldSwitchSubscribers.subscribe(std::move(cb));
    }

    void editor_world::unregister_world_switch_callback(h32<editor_world_switch> h)
    {
        m_worldSwitchSubscribers.unsubscribe(h);
    }
}