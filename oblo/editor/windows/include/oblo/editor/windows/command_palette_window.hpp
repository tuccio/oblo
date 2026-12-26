#pragma once

#include <oblo/core/dynamic_array.hpp>
#include <oblo/core/string/string.hpp>
#include <oblo/core/string/string_view.hpp>
#include <oblo/core/uuid.hpp>
#include <oblo/ecs/handles.hpp>
#include <oblo/editor/window_handle.hpp>
#include <oblo/ui/ui.hpp>

namespace oblo
{
    class asset_registry;
    class service_registry;
}

namespace oblo::editor
{
    class asset_editor_manager;
    class editor_world;
    struct registered_commands;
    class scene_undo_context;
    class undo_stack;
    struct window_update_context;

    class command_palette_window
    {
    public:
        ~command_palette_window();

        void init(const window_update_context& ctx);
        bool update(const window_update_context& ctx);

    private:
        enum class palette_mode : u8
        {
            commands,
            pick_entity_select,
            pick_entity_delete,
            pick_scene_open,
        };

        enum class builtin_action : u8
        {
            spawn_registered,
            pick_open_scene,
            undo,
            redo,
            clear_history,
            create_entity,
            delete_selected,
            frame_selected,
            pick_delete_entity,
            pick_select_entity,
            open_viewport,
            open_hierarchy,
            open_inspector,
            open_history,
            open_options,
            open_shortcuts,
            open_frame_graph,
            open_frame_capture,
        };

        struct palette_entry
        {
            builtin_action action{};
            string label;
            string_view shortcut;
            u32 spawnIndex{};
            bool enabled{true};
        };

        struct scene_candidate
        {
            uuid assetId{};
            string name;
        };

        struct active_scene_context
        {
            window_handle sceneWindow{};
            editor_world* world{};
            undo_stack* undo{};
            scene_undo_context* undoCtx{};
        };

        active_scene_context resolve_active_scene(const window_update_context& ctx) const;
        void reset_filter();
        void build_command_entries(const window_update_context& ctx, const active_scene_context& scene);
        void build_entity_entries(const active_scene_context& scene);
        void build_scene_entries();
        bool execute_command(const window_update_context& ctx,
            const active_scene_context& scene,
            const palette_entry& entry);

    private:
        registered_commands* m_commands{};
        asset_editor_manager* m_assetEditorManager{};
        asset_registry* m_assetRegistry{};
        palette_mode m_mode{palette_mode::commands};
        char m_filterBuf[256]{};
        u32 m_filterLen{0};
        u32 m_selectedIndex{0};
        bool m_focusSearch{true};
        dynamic_array<palette_entry> m_entries;
        dynamic_array<ecs::entity> m_entityCandidates;
        dynamic_array<scene_candidate> m_sceneCandidates;
    };
}
