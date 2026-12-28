#pragma once

#include <oblo/core/handle.hpp>
#include <oblo/core/string/string_view.hpp>
#include <oblo/core/time/time.hpp>
#include <oblo/core/types.hpp>
#include <oblo/math/vec2u.hpp>
#include <oblo/math/vec3.hpp>
#include <oblo/renderer/data/camera_buffer.hpp>
#include <oblo/renderer/graph/forward.hpp>

namespace oblo::ui
{
    class context;
    struct rect;
}

namespace oblo::editor
{
    class ui_shell;

    class orbit_preview_viewport
    {
    public:
        f32 tick_dt();

        camera_buffer build_camera_buffer(vec2u resolution, f32 nearPlane = 0.05f, f32 farPlane = 200.f) const;

        void draw_graph_output(ui_shell& shell,
            ui::context& ui,
            frame_graph& fg,
            h32<frame_graph_subgraph> graph,
            string_view outputPin,
            const ui::rect& imgRect);

    private:
        void update_controls(ui::context& ui, const ui::rect& imgRect);

        f32 m_yaw{0.6f};
        f32 m_pitch{0.35f};
        f32 m_distance{5.f};
        f32 m_minDistance{0.5f};
        f32 m_maxDistance{50.f};
        vec3 m_target{0.f, 0.f, 0.f};
        time m_lastTime{};
        bool m_hasTime{false};
        bool m_orbiting{false};
    };
}
