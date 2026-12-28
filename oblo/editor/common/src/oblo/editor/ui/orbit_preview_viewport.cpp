#include <oblo/editor/ui/orbit_preview_viewport.hpp>

#include <oblo/core/time/clock.hpp>
#include <oblo/editor/ui/ui_shell.hpp>
#include <oblo/math/angle.hpp>
#include <oblo/math/view_projection.hpp>
#include <oblo/ui/ui.hpp>

#include <cmath>

namespace oblo::editor
{
    f32 orbit_preview_viewport::tick_dt()
    {
        const time now = clock::now();
        const f32 dt = m_hasTime ? min(0.1f, to_f32_seconds(now - m_lastTime)) : (1.f / 60.f);
        m_lastTime = now;
        m_hasTime = true;
        return dt;
    }

    void orbit_preview_viewport::update_controls(ui::context& u, const ui::rect& imgRect)
    {
        const vec2 mp = u.mouse_position();
        const bool imgHovered = imgRect.contains(mp) && !u.is_any_popup_open();

        if (imgHovered && u.mouse_wheel().y != 0.f)
        {
            m_distance = max(m_minDistance, min(m_maxDistance, m_distance * (1.f - u.mouse_wheel().y * 0.1f)));
        }

        if (imgHovered && u.mouse_clicked_this_frame(mouse_key::left))
        {
            m_orbiting = true;
        }

        if (m_orbiting)
        {
            if (u.mouse_down_this_frame(mouse_key::left))
            {
                const vec2 delta = u.mouse_delta();
                m_yaw -= delta.x * 0.008f;
                m_pitch = max(-1.4f, min(1.4f, m_pitch + delta.y * 0.008f));
            }
            else
            {
                m_orbiting = false;
            }
        }
    }

    camera_buffer orbit_preview_viewport::build_camera_buffer(vec2u resolution, f32 nearPlane, f32 farPlane) const
    {
        const f32 aspect = f32(max(1u, resolution.y)) / f32(max(1u, resolution.x));
        const f32 cp = std::cos(m_pitch);
        const vec3 camPos = m_target +
            vec3{
                m_distance * cp * std::sin(m_yaw),
                m_distance * std::sin(m_pitch),
                m_distance * cp * std::cos(m_yaw),
            };

        const mat4 view = make_look_at(camPos, {0.f, 1.f, 0.f}, m_target);
        mat4 invProj{};
        const mat4 proj = make_perspective_matrix(60_deg, aspect, nearPlane, farPlane, &invProj);
        const mat4 vp = proj * view;

        camera_buffer cam{};
        cam.view = view;
        cam.projection = proj;
        cam.viewProjection = vp;
        cam.invProjection = invProj;
        cam.lastFrameViewProjection = vp;
        cam.position = camPos;
        cam.lastFramePosition = camPos;
        cam.near = nearPlane;
        cam.far = farPlane;
        return cam;
    }

    void orbit_preview_viewport::draw_graph_output(ui_shell& shell,
        ui::context& u,
        frame_graph& fg,
        h32<frame_graph_subgraph> graph,
        string_view outputPin,
        const ui::rect& imgRect)
    {
        update_controls(u, imgRect);

        const auto texId = shell.add_external_image(fg, graph, outputPin);
        ui::draw_command imgCmd{};
        imgCmd.kind = ui::draw_command_kind::textured_rect;
        imgCmd.fill = {1.f, 1.f, 1.f, 1.f};
        imgCmd.texturedRect = {
            .bounds = imgRect,
            .uvRect = {0.f, 0.f, 1.f, 1.f},
            .texture = texId,
        };
        u.add_layer_draw_command(imgCmd, ui::draw_layer::floating, &imgRect);
    }
}
