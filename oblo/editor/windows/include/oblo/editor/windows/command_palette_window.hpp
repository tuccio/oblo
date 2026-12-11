#pragma once

#include <oblo/editor/ui/oblo_ui_host.hpp>

namespace oblo
{
    class frame_graph;
}

namespace oblo::editor
{
    class editor_world;
    struct registered_commands;
    struct window_update_context;

    class viewport;

    class command_palette_window
    {
    public:
        ~command_palette_window();

        void init(const window_update_context& ctx);
        bool update(const window_update_context& ctx);

    private:
        registered_commands* m_commands{};
        editor_world* m_editorWorld{};
        frame_graph* m_frameGraph{};
        oblo_ui_host m_uiHost;
        char m_filterBuf[256]{};
        u32 m_filterLen{0};
        u32 m_selectedIndex{0};
        ::oblo::ui::text_input_state m_filterState{.focused = true};
    };
}
