#pragma once

#include <oblo/core/handle.hpp>
#include <oblo/core/string/string_view.hpp>
#include <oblo/core/types.hpp>
#include <oblo/math/vec2u.hpp>
#include <oblo/math/vec3.hpp>
#include <oblo/renderer/data/camera_buffer.hpp>
#include <oblo/renderer/graph/forward.hpp>

#include <chrono>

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
        f32 yaw{0.6f};
        f32 pitch{0.35f};
        f32 distance{5.f};
        f32 minDistance{0.5f};
        f32 maxDistance{50.f};
        vec3 target{0.f, 0.f, 0.f};

        f32 tick_dt();
        void update_controls(ui::context& ui, const ui::rect& imgRect);

        camera_buffer build_camera_buffer(vec2u resolution, f32 nearPlane = 0.05f, f32 farPlane = 200.f) const;

        void draw_graph_output(ui_shell& shell,
            ui::context& ui,
            frame_graph& fg,
            h32<frame_graph_subgraph> graph,
            string_view outputPin,
            const ui::rect& imgRect) const;

    private:
        std::chrono::steady_clock::time_point m_lastTime{};
        bool m_hasTime{false};
        bool m_orbiting{false};
    };
}
