#pragma once

#include <oblo/ui/ui.hpp>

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
        char m_filterBuf[256]{};
        u32 m_filterLen{0};
        u32 m_selectedIndex{0};
        ui::text_input_state m_filterState{.focused = true};
    };
}
