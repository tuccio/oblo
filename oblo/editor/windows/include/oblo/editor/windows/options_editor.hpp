#pragma once

#include <oblo/editor/ui/oblo_ui_host.hpp>

namespace oblo
{
    class frame_graph;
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
        bool update(const window_update_context&);

    private:
        options_manager* m_options{};
        frame_graph* m_frameGraph{};
        oblo_ui_host m_uiHost;
    };
}
