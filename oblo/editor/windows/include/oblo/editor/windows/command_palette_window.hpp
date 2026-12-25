#pragma once

#include <oblo/core/dynamic_array.hpp>
#include <oblo/core/string/string.hpp>
#include <oblo/core/string/string_view.hpp>
#include <oblo/ecs/handles.hpp>
#include <oblo/ui/ui.hpp>

namespace oblo::editor
{
    class editor_world;
    struct registered_commands;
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
        };

        enum class builtin_action : u8
        {
            spawn_registered,
            undo,
            redo,
            clear_history,
            create_entity,
            delete_selected,
            pick_delete_entity,
            pick_select_entity,
            open_viewport,
            open_hierarchy,
            open_inspector,
            open_history,
            open_options,
        };

        struct palette_entry
        {
            builtin_action action{};
            string label;
            string_view shortcut;
            u32 spawnIndex{};
            bool enabled{true};
        };

        void reset_filter();
        void build_command_entries(const window_update_context& ctx);
        void build_entity_entries();
        bool execute_command(const window_update_context& ctx, const palette_entry& entry);

    private:
        registered_commands* m_commands{};
        editor_world* m_editorWorld{};
        palette_mode m_mode{palette_mode::commands};
        char m_filterBuf[256]{};
        u32 m_filterLen{0};
        u32 m_selectedIndex{0};
        bool m_focusSearch{true};
        dynamic_array<palette_entry> m_entries;
        dynamic_array<ecs::entity> m_entityCandidates;
    };
}
