#pragma once

#include <oblo/core/types.hpp>

namespace oblo
{
    class options_manager;
}

namespace oblo::editor
{
    struct window_update_context;

    class options_editor final
    {
    public:
        ~options_editor();

        void init(const window_update_context& ctx);
        bool update(const window_update_context& ctx);

    private:
        options_manager* m_options{};
        char m_filterBuf[128]{};
        u32 m_filterLen{};
        bool m_focusFilter{true};
    };
}
