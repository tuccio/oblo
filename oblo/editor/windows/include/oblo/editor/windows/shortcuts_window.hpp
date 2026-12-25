#pragma once

#include <oblo/core/string/string_view.hpp>
#include <oblo/core/types.hpp>

namespace oblo::editor
{
    class shortcut_registry;
    struct window_update_context;

    class shortcuts_window final
    {
    public:
        bool init(const window_update_context& ctx);
        bool update(const window_update_context& ctx);

    private:
        shortcut_registry* m_shortcuts{};
        string_view m_capturingId{};
        char m_filterBuf[128]{};
        u32 m_filterLen{};
        bool m_focusFilter{true};
    };
}
