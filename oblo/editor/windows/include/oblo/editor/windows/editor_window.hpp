#pragma once

#include <oblo/editor/ui/oblo_ui_host.hpp>
#include <oblo/math/vec2u.hpp>
#include <oblo/renderer/graph/forward.hpp>

namespace oblo::editor
{
    class asset_editor_manager;
    struct window_update_context;

    enum class editor_window_event
    {
        none,
        minimize,
        maximize,
        restore,
        close,
    };

    class editor_window final
    {
    public:
        ~editor_window();

        void init(const window_update_context& ctx);
        bool update(const window_update_context& ctx);

        editor_window_event get_last_window_event() const;
        bool is_draggable_space(const vec2u& position) const;
        bool is_maximize_button(const vec2u& position) const;

        void set_is_maximized(bool isMaximized);

    private:
        void draw_main_bar(const window_update_context& ctx, f32 x, f32 y, f32 width, f32 height);

    private:
        asset_editor_manager* m_assetEditorManager{};
        oblo_ui_host m_uiHost;
        frame_graph* m_frameGraph{};
        bool m_menuOpenLastFrame{};

        editor_window_event m_lastEvent{};
        vec2u m_draggableAreaMin{};
        vec2u m_draggableAreaMax{};
        vec2u m_maxButtonMin{};
        vec2u m_maxButtonMax{};

        u64 m_appIconId{};

        bool m_isMaximized{};
    };
}