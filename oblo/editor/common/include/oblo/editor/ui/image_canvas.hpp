#pragma once

#include <oblo/core/utility.hpp>
#include <oblo/math/vec2.hpp>
#include <oblo/ui/ui.hpp>

#include <cmath>

namespace oblo::editor
{
    struct image_canvas_state
    {
        vec2 panOffset{};
        f32 zoom{1.f};
        bool isPanning{};

        void reset() noexcept
        {
            panOffset = {};
            zoom = 1.f;
            isPanning = false;
        }
    };

    /// @brief Handles panning (left/middle drag) and cursor-centered zooming (mouse wheel) for a textured rect
    /// drawn inside @p canvasRect, returning the resolved draw bounds.
    inline void update_and_draw_image_canvas(ui::context& ctx,
        ui::layout_id canvasId,
        const ui::rect& canvasRect,
        h32<ui::texture> texture,
        vec2 imageSize,
        image_canvas_state& state)
    {
        const vec2 baseSize = (imageSize.x > 0.f && imageSize.y > 0.f) ? imageSize : vec2{canvasRect.width, canvasRect.height};

        const bool hovered = ctx.is_hovered(canvasId);
        const bool dragDown = ctx.mouse_down_this_frame(mouse_key::left) || ctx.mouse_down_this_frame(mouse_key::middle);
        const bool dragPressed =
            ctx.pressed_id() == canvasId && (ctx.mouse_down_this_frame(mouse_key::left) || ctx.mouse_down_this_frame(mouse_key::middle));

        if (dragPressed)
        {
            state.isPanning = true;
        }
        else if (!dragDown)
        {
            state.isPanning = false;
        }

        if (state.isPanning)
        {
            state.panOffset.x += ctx.mouse_delta().x;
            state.panOffset.y += ctx.mouse_delta().y;
        }

        if (hovered)
        {
            const f32 wheelY = ctx.mouse_wheel().y;
            if (wheelY != 0.f)
            {
                const f32 oldZoom = state.zoom;
                const f32 factor = std::pow(1.15f, wheelY);
                const f32 newZoom = min(max(oldZoom * factor, 0.1f), 32.f);

                // Zoom around the cursor position inside canvasRect.
                const vec2 cursorLocal{
                    ctx.mouse_position().x - canvasRect.x,
                    ctx.mouse_position().y - canvasRect.y,
                };
                const vec2 imagePoint{
                    (cursorLocal.x - state.panOffset.x) / oldZoom,
                    (cursorLocal.y - state.panOffset.y) / oldZoom,
                };
                state.zoom = newZoom;
                state.panOffset.x = cursorLocal.x - imagePoint.x * newZoom;
                state.panOffset.y = cursorLocal.y - imagePoint.y * newZoom;
                ctx.consume_mouse_wheel();
            }
        }

        const f32 drawW = baseSize.x * state.zoom;
        const f32 drawH = baseSize.y * state.zoom;

        ui::draw_command cmd{};
        cmd.kind = ui::draw_command_kind::textured_rect;
        cmd.fill = {1.f, 1.f, 1.f, 1.f};
        cmd.texturedRect = {
            .bounds = {canvasRect.x + state.panOffset.x, canvasRect.y + state.panOffset.y, drawW, drawH},
            .uvRect = {0.f, 0.f, 1.f, 1.f},
            .texture = texture,
        };
        ctx.add_draw_command(cmd, &canvasRect);
    }
}
