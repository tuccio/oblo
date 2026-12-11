#pragma once

#include <oblo/core/string/string_builder.hpp>
#include <oblo/core/types.hpp>
#include <oblo/editor/ui/oblo_ui_host.hpp>

#include <memory>

namespace oblo
{
    class frame_graph;
}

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
        frame_graph* m_frameGraph{};
        oblo_ui_host m_uiHost;
        bool m_autoScroll{true};
        std::unique_ptr<state> m_state;
    };
}