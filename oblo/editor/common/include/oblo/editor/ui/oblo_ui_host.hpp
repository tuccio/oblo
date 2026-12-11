#pragma once

#include <oblo/core/dynamic_array.hpp>
#include <oblo/core/handle.hpp>
#include <oblo/input/input_event.hpp>
#include <oblo/math/vec2u.hpp>
#include <oblo/renderer/graph/forward.hpp>
#include <oblo/renderer/graph/frame_graph_template.hpp>
#include <oblo/ui/renderer/ui_layout_atlas_cache.hpp>
#include <oblo/ui/ui.hpp>

namespace oblo::editor
{
    // Hosts an oblo::ui::context inside a Dear ImGui window during incremental migration.
    // Renders oblo::ui to an offscreen frame_graph subgraph and displays it via ImGui::Image.
    class oblo_ui_host
    {
    public:
        bool init(frame_graph& fg, const frame_graph_registry& registry);
        void shutdown(frame_graph& fg);

        bool begin_frame(f32 dt);
        void end_frame(frame_graph& fg);

        ::oblo::ui::context& ui()
        {
            return m_ui;
        }

    private:
        ::oblo::ui::context m_ui;
        ui_atlas_cache m_atlasCache;
        frame_graph_template m_graphTemplate;
        h32<frame_graph_subgraph> m_subgraph{};
        dynamic_array<input_event> m_events;
        vec2u m_resolution{1, 1};
        bool m_initialized{false};
    };
}
