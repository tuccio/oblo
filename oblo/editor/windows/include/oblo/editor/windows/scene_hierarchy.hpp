#pragma once

#include <oblo/core/types.hpp>
#include <oblo/ecs/forward.hpp>
#include <oblo/editor/ui/oblo_ui_host.hpp>

namespace oblo
{
    class frame_graph;
}

namespace oblo::editor
{
    class editor_world;
    struct window_update_context;

    class scene_hierarchy final
    {
    public:
        ~scene_hierarchy();

        void init(const window_update_context& ctx);
        bool update(const window_update_context& ctx);

    private:
        editor_world* m_editorWorld{};
        frame_graph* m_frameGraph{};
        oblo_ui_host m_uiHost;
        u32 m_lastRefreshEvent{};
        vec2 m_contextMenuPos{};

        ecs::entity m_renameEntity{};
        char m_renameBuffer[128]{};
        u32 m_renameLength{};
        ui::text_input_state m_renameInputState{};
    };
}
