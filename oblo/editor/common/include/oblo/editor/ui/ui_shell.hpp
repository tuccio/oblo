#pragma once

#include <oblo/core/dynamic_array.hpp>
#include <oblo/core/handle.hpp>
#include <oblo/core/invoke/function_ref.hpp>
#include <oblo/core/span.hpp>
#include <oblo/core/string/hashed_string_view.hpp>
#include <oblo/core/string/string.hpp>
#include <oblo/core/types.hpp>
#include <oblo/core/unique_ptr.hpp>
#include <oblo/core/unordered_map.hpp>
#include <oblo/input/input_event.hpp>
#include <oblo/math/vec2u.hpp>
#include <oblo/renderer/graph/forward.hpp>
#include <oblo/renderer/graph/frame_graph_template.hpp>
#include <oblo/ui/docking.hpp>
#include <oblo/ui/renderer/ui_layout_atlas_cache.hpp>
#include <oblo/ui/ui.hpp>

namespace oblo::editor
{
    class ui_window_host;

    class ui_shell
    {
    public:
        ui_shell();
        ~ui_shell();

        bool init(frame_graph& fg, ui_window_host* windowHost = nullptr);
        void shutdown(frame_graph& fg);

        void set_modal_loop_callback(function_ref<void()> fn);

        bool load_layout_from_file(cstring_view path);
        bool save_layout_to_file(cstring_view path) const;

        void begin_frame(
            frame_graph& fg, span<const input_event> events, time dt, vec2u resolution, f32 dpiScale = 1.f);
        void end_frame(frame_graph& fg);

        void begin_dock_area(f32 topOffset);

        bool begin_panel(hashed_string_view panelId,
            string_view title,
            bool* pOpen = nullptr,
            ui::dock_zone defaultZone = ui::dock_zone::none,
            vec2 defaultSize = {720.f, 520.f});
        void end_panel();

        void remove_panel(hashed_string_view panelId);

        bool focus_panel(hashed_string_view panelId);

        // Returns the screen-space content rect of the currently open panel (between begin_panel/end_panel).
        ui::rect current_panel_rect() const
        {
            return m_currentPanelRect;
        }

        h32<ui::texture> add_external_image(frame_graph& fg, h32<frame_graph_subgraph> subgraph, string_view output);

        // Renders a game-owned ui::context into a dedicated overlay subgraph using its own
        // font atlas cache and returns an external image handle ready to composite over the viewport.
        h32<ui::texture> render_game_ui(frame_graph& fg, const ui::context& gameUi, vec2u resolution);

        void set_clipboard_callbacks(ui::clipboard_callbacks cb);
        ui::cursor_shape requested_cursor() const;

        ui::context& ui()
        {
            return *m_activeUi;
        }

        ui::dock_space& dock_space()
        {
            return m_dockSpace;
        }

        static ui::layout_id make_panel_id(hashed_string_view panelId) noexcept
        {
            return ui::layout_id{u32(panelId.hash())};
        }

        h32<frame_graph_subgraph> get_subgraph() const
        {
            return m_subgraph;
        }

        vec2u get_resolution() const
        {
            return m_resolution;
        }

        f32 get_dt_seconds() const
        {
            return m_dtSeconds;
        }

        span<const input_event> active_input_events() const
        {
            return m_activeInputEvents;
        }

    private:
        struct native_panel_window;

        native_panel_window* find_native_window(ui::layout_id id);
        native_panel_window* create_native_window(
            frame_graph& fg, ui::layout_id id, string_view title, ui::rect bounds, bool closable);
        void destroy_native_window(frame_graph& fg, native_panel_window& win);

    private:
        ui_window_host* m_windowHost{};
        function_ref<void()> m_modalLoopCallback{};
        ui::clipboard_callbacks m_clipboardCallbacks{};
        ui::context m_ui;
        ui::context* m_activeUi{&m_ui};
        ui::dock_space m_dockSpace;
        ui_atlas_cache m_atlasCache;
        ui_atlas_cache m_gameUiAtlasCache;
        frame_graph_template m_graphTemplate;
        frame_graph_template m_pushImageTemplate;
        h32<frame_graph_subgraph> m_subgraph{};
        h32<frame_graph_subgraph> m_gameUiSubgraph{};
        h32<frame_graph_subgraph> m_activeSubgraph{};
        dynamic_array<h32<frame_graph_subgraph>> m_pushSubgraphs;
        dynamic_array<h32<frame_graph_subgraph>>* m_activePushSubgraphs{&m_pushSubgraphs};
        dynamic_array<unique_ptr<native_panel_window>> m_nativeWindows;
        unordered_map<ui::layout_id, unique_ptr<string>> m_panelTitles;
        frame_graph* m_currentFrameGraph{};
        span<const input_event> m_mainInputEvents{};
        span<const input_event> m_activeInputEvents{};
        time m_currentDt{};
        vec2u m_resolution{};
        f32 m_dtSeconds{0.016f};
        ui::rect m_currentPanelRect{};
        bool m_dockAreaActive{};
        bool m_initialized{};
    };
}
