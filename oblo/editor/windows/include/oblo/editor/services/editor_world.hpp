#pragma once

#include <oblo/core/dynamic_array.hpp>
#include <oblo/core/subscribe/subscriber_dispatcher.hpp>
#include <oblo/core/uuid.hpp>
#include <oblo/editor/data/time_stats.hpp>
#include <oblo/editor/services/selected_entities.hpp>
#include <oblo/math/vec2.hpp>

#include <functional>

namespace oblo
{
    namespace ecs
    {
        class entity_registry;
    }

    struct game_ui_overlay;
    class scene_renderer;
    class service_registry;
}

namespace oblo::editor
{
    struct editor_world_switch;

    class editor_world
    {
    public:
        using switch_callback_type = std::function<void()>;

    public:
        void switch_world(ecs::entity_registry& entityRegistry, const service_registry& services);
        void detach_world();

        const uuid& get_scene_id() const;
        void set_scene_id(const uuid& sceneId);

        u32 acquire_viewport_slot();
        void release_viewport_slot(u32 slot);
        u32 get_active_viewport_count() const;

        ecs::entity_registry* get_entity_registry() const;
        scene_renderer* get_scene_renderer() const;
        game_ui_overlay* get_game_ui_overlay() const;
        const selected_entities* get_selected_entities() const;
        selected_entities* get_selected_entities();

        const time_stats& get_time_stats() const;
        void set_time_stats(const time_stats& timeStats);

        struct viewport_input_transform
        {
            vec2 origin{};
            vec2 size{1280.f, 720.f};
            f32 dpiScale{1.f};
        };

        void set_viewport_input_transform(const viewport_input_transform& transform);
        const viewport_input_transform& get_viewport_input_transform() const;

        bool is_playing() const;
        void set_playing(bool playing);

        void request_play();
        void request_stop();
        bool consume_play_request();
        bool consume_stop_request();

        h32<editor_world_switch> register_world_switch_callback(std::function<void()> cb);
        void unregister_world_switch_callback(h32<editor_world_switch> h);

    private:
        ecs::entity_registry* m_entityRegistry{};
        scene_renderer* m_sceneRenderer{};
        game_ui_overlay* m_gameUiOverlay{};
        uuid m_sceneId{};
        dynamic_array<bool> m_viewportSlots;
        selected_entities m_selectedEntities;
        time_stats m_timeStats{};
        viewport_input_transform m_viewportInputTransform{};
        bool m_isPlaying{};
        bool m_playRequested{};
        bool m_stopRequested{};
        subscriber_dispatcher<editor_world_switch, switch_callback_type> m_worldSwitchSubscribers;
    };
}
