#include <oblo/editor/ui/orbit_preview_viewport.hpp>

#include <oblo/core/time/clock.hpp>
#include <oblo/editor/ui/ui_shell.hpp>
#include <oblo/math/angle.hpp>
#include <oblo/math/frustum.hpp>
#include <oblo/math/view_projection.hpp>
#include <oblo/ui/ui.hpp>

#include <cmath>

namespace oblo::editor
{
    ui::rect orbit_preview_viewport::image_rect(const ui::rect& panelRect, f32 toolbarHeight)
    {
        return {
            panelRect.x,
            panelRect.y + toolbarHeight,
            panelRect.width,
            max(panelRect.height - toolbarHeight, 1.f),
        };
    }

    bool orbit_preview_viewport::toolbar_button(ui::context& u, ui::layout_id id, hashed_string_view label, bool active)
    {
        const ui::theme& t = u.get_theme();
        const bool hov = u.is_hovered(id);
        const ui::color bg =
            active ? ui::color{t.accent.r, t.accent.g, t.accent.b, 0.24f} : (hov ? t.frameBgHovered : t.frameBg);
        {
            auto pill = ui::container_builder{}
                            .id(id)
                            .direction(ui::layout_direction::left_to_right)
                            .width(ui::fit_size())
                            .height(ui::fixed_size(20.f))
                            .background_color(bg)
                            .border_color(t.border)
                            .border_width(1.f)
                            .corner_radius(4.f)
                            .padding({8.f, 8.f, 0.f, 0.f})
                            .align_y(ui::alignment_y::center)
                            .build(u.get_layout());
            ui::label(u, {}, label, {.textColor = active ? t.text : t.textDisabled});
        }
        return u.was_clicked(id);
    }

    bool orbit_preview_viewport::overlay_icon_button(
        ui::context& u, ui::layout_id id, hashed_string_view icon, bool active)
    {
        const ui::theme& t = u.get_theme();
        const bool hov = u.is_hovered(id);
        {
            auto box = ui::container_builder{}
                           .id(id)
                           .width(ui::fixed_size(24.f))
                           .height(ui::fixed_size(24.f))
                           .background_color((hov || active) ? t.frameBgHovered : ui::color{0.11f, 0.12f, 0.15f, 0.88f})
                           .border_color(active ? t.accent : t.border)
                           .border_width(1.f)
                           .corner_radius(t.cornerRadius)
                           .align(ui::alignment::center())
                           .build(u.get_layout());

            ui::label(u,
                {},
                icon,
                {
                    .textColor = (hov || active) ? t.text : t.textDisabled,
                    .padding = {},
                });
        }
        return u.was_clicked(id);
    }

    void orbit_preview_viewport::set_orbit(f32 yaw, f32 pitch, f32 distance)
    {
        m_yaw = yaw;
        m_pitch = max(-1.4f, min(1.4f, pitch));
        m_distance = max(m_minDistance, min(m_maxDistance, distance));
    }

    void orbit_preview_viewport::set_distance_range(f32 minDistance, f32 maxDistance)
    {
        m_minDistance = minDistance;
        m_maxDistance = max(minDistance, maxDistance);
        m_distance = max(m_minDistance, min(m_maxDistance, m_distance));
    }

    void orbit_preview_viewport::set_target(const vec3& target)
    {
        m_target = target;
    }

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
        const mat4 proj = make_perspective_matrix(60_deg, aspect, nearPlane, farPlane);
        const mat4 vp = proj * view;
        const mat4 invViewProj = inverse(vp).assert_value_or(mat4::identity());
        const mat4 invProj = inverse(proj).assert_value_or(mat4::identity());

        camera_buffer cam{
            .view = view,
            .projection = proj,
            .viewProjection = vp,
            .invViewProjection = invViewProj,
            .invProjection = invProj,
            .lastFrameViewProjection = vp,
            .frustum = make_frustum_from_inverse_view_projection(invViewProj),
            .position = camPos,
            .near = nearPlane,
            .lastFramePosition = camPos,
            .far = farPlane,
        };
        return cam;
    }

    void orbit_preview_viewport::draw_graph_output(ui_shell& shell,
        ui::context& u,
        frame_graph& fg,
        h32<frame_graph_subgraph> graph,
        string_view outputPin,
        const ui::rect& imgRect,
        bool floatingLayer)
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

        if (floatingLayer)
        {
            u.add_layer_draw_command(imgCmd, ui::draw_layer::floating, &imgRect);
        }
        else
        {
            u.add_draw_command(imgCmd);
        }
    }
}
