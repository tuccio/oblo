#pragma once

#include <oblo/core/string/string_builder.hpp>
#include <oblo/core/types.hpp>

#include <oblo/core/unique_ptr.hpp>

namespace oblo::editor
{
    class log_queue;
    struct window_update_context;

    class console_window final
    {
    public:
        console_window();
        console_window(const console_window&) = delete;
        console_window(console_window&&) = delete;
        ~console_window();

        void init(const window_update_context&);
        bool update(const window_update_context&);

    private:
        class state;

    private:
        const log_queue* m_logQueue{};
        bool m_autoScroll{true};
        bool m_timestamps{false};
        unique_ptr<state> m_state;
    };
}