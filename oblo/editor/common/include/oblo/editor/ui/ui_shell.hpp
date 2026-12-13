#pragma once

#include <oblo/core/dynamic_array.hpp>
#include <oblo/core/handle.hpp>
#include <oblo/core/span.hpp>
#include <oblo/core/string/hashed_string_view.hpp>
#include <oblo/core/string/string.hpp>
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
    class ui_shell
    {
    public:
        bool init(frame_graph& fg);
        void shutdown(frame_graph& fg);

        bool load_layout_from_file(cstring_view path);
        bool save_layout_to_file(cstring_view path) const;

        void begin_frame(frame_graph& fg, span<const input_event> events, time dt, vec2u resolution, f32 dpiScale = 1.f);
        void end_frame(frame_graph& fg);

        void begin_dock_area(f32 topOffset);

        bool begin_panel(hashed_string_view panelId,
            string_view title,
            bool* pOpen = nullptr,
            ::oblo::ui::dock_zone defaultZone = ::oblo::ui::dock_zone::center);
        void end_panel();

        void remove_panel(hashed_string_view panelId);

        // Returns the screen-space content rect of the currently open panel (between begin_panel/end_panel).
        ::oblo::ui::rect current_panel_rect() const
        {
            return m_currentPanelRect;
        }

        h32<::oblo::ui::texture> add_external_image(
            frame_graph& fg, h32<frame_graph_subgraph> subgraph, string_view output);

        ::oblo::ui::context& ui()
        {
            return m_ui;
        }

        ::oblo::ui::dock_space& dock_space()
        {
            return m_dockSpace;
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

    private:
        ::oblo::ui::context m_ui;
        ::oblo::ui::dock_space m_dockSpace;
        ui_atlas_cache m_atlasCache;
        frame_graph_template m_graphTemplate;
        frame_graph_template m_pushImageTemplate;
        h32<frame_graph_subgraph> m_subgraph{};
        dynamic_array<h32<frame_graph_subgraph>> m_pushSubgraphs;
        unordered_map<::oblo::ui::layout_id, string> m_panelTitles;
        vec2u m_resolution{};
        f32 m_dtSeconds{0.016f};
        ::oblo::ui::rect m_currentPanelRect{};
        bool m_dockAreaActive{};
        bool m_initialized{};
    };
}
