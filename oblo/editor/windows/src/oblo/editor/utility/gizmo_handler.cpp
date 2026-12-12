#include <oblo/editor/utility/gizmo_handler.hpp>

#include <oblo/core/array_size.hpp>
#include <oblo/core/debug.hpp>
#include <oblo/core/dynamic_array.hpp>
#include <oblo/core/pair.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/core/unreachable.hpp>
#include <oblo/ecs/entity_registry.hpp>
#include <oblo/editor/ui/constants.hpp>
#include <oblo/editor/utility/placement_collision.hpp>
#include <oblo/graphics/components/camera_component.hpp>
#include <oblo/graphics/components/gpu_components.hpp>
#include <oblo/graphics/components/mesh_internal.hpp>
#include <oblo/graphics/components/skin_component.hpp>
#include <oblo/graphics/components/viewport_component.hpp>
#include <oblo/math/aabb.hpp>
#include <oblo/math/constants.hpp>
#include <oblo/math/plane.hpp>
#include <oblo/math/ray.hpp>
#include <oblo/math/transform.hpp>
#include <oblo/math/view_projection.hpp>
#include <oblo/resource/resource_registry.hpp>
#include <oblo/scene/components/children_component.hpp>
#include <oblo/scene/components/global_transform_component.hpp>
#include <oblo/scene/components/parent_component.hpp>
#include <oblo/scene/components/position_component.hpp>
#include <oblo/scene/components/rotation_component.hpp>
#include <oblo/scene/components/scale_component.hpp>
#include <oblo/scene/resources/mesh.hpp>
#include <oblo/scene/resources/skeleton.hpp>
#include <oblo/ui/ui.hpp>

#include <imgui.h>

#include <cmath>

namespace oblo::editor
{
    namespace
    {
        constexpr u32 AxisCount = 3;

        constexpr vec3 AxisDirections[AxisCount] = {
            {1.f, 0.f, 0.f},
            {0.f, 1.f, 0.f},
            {0.f, 0.f, 1.f},
        };

        constexpr f32 AxisLengthPixels = 90.f;
        constexpr f32 AxisThickness = 2.f;
        constexpr f32 ArrowHeadSize = 8.f;
        constexpr f32 HandlePickThreshold = 3.f;
        constexpr f32 PlaneSizePixels = 32.f;
        constexpr f32 RingRadiusPixels = 70.f;
        constexpr f32 RingThickness = 2.5f;
        constexpr u32 RingSegments = 48;
        constexpr f32 ScaleBoxSizePixels = 7.f;

        constexpr ImU32 ActiveColor = IM_COL32(255, 200, 60, 255);
        constexpr ImU32 HoverColor = IM_COL32(255, 255, 255, 255);
        constexpr ImU32 ViewRingColor = IM_COL32(255, 255, 255, 160);
        constexpr u32 PlaneAlpha = 0x50u;

        ImU32 axis_color(u32 axis)
        {
            switch (axis)
            {
            case 0:
                return ImGui::ColorConvertFloat4ToU32({colors::red.r, colors::red.g, colors::red.b, colors::red.a});
            case 1:
                return ImGui::ColorConvertFloat4ToU32(
                    {colors::green.r, colors::green.g, colors::green.b, colors::green.a});
            case 2:
                return ImGui::ColorConvertFloat4ToU32({colors::blue.r, colors::blue.g, colors::blue.b, colors::blue.a});
            default:
                unreachable();
            }
        }

        constexpr ImU32 with_alpha(ImU32 rgb, u32 alpha)
        {
            return (rgb & 0x00FFFFFFu) | (alpha << 24u);
        }

        constexpr u32 color_channel(ImU32 c, u8 shift)
        {
            return (c >> shift) & 0xFFu;
        }

        ImU32 blend_colors(ImU32 a, ImU32 b)
        {
            return IM_COL32((color_channel(a, IM_COL32_R_SHIFT) + color_channel(b, IM_COL32_R_SHIFT)) / 2,
                (color_channel(a, IM_COL32_G_SHIFT) + color_channel(b, IM_COL32_G_SHIFT)) / 2,
                (color_channel(a, IM_COL32_B_SHIFT) + color_channel(b, IM_COL32_B_SHIFT)) / 2,
                255);
        }

        vec2 world_to_screen(const mat4& viewProj, vec2 origin, vec2 size, const vec3& p)
        {
            const vec4 projected = viewProj * vec4{p.x, p.y, p.z, 1.f};
            const vec2 ndc = vec2{projected.x, projected.y} / projected.w;

            return {
                origin.x + (ndc.x + 1.f) * .5f * size.x,
                origin.y + (1.f - ndc.y) * .5f * size.y,
            };
        }

        ray screen_to_world_ray(const mat4& invViewProj, vec2 origin, vec2 size, vec2 screen)
        {
            const vec2 ndc = {
                (screen.x - origin.x) / size.x * 2.f - 1.f,
                1.f - (screen.y - origin.y) / size.y * 2.f,
            };

            const auto unproject = [&invViewProj, &ndc](f32 z) -> vec3
            {
                const vec4 world = invViewProj * vec4{ndc.x, ndc.y, z, 1.f};
                return vec3{world.x, world.y, world.z} / world.w;
            };

            // The projection matrix uses reverse-Z, so near maps to clip z = 1 and far to clip z = 0.
            const vec3 near = unproject(1.f);
            const vec3 far = unproject(0.f);

            return ray{.origin = near, .direction = normalize(far - near)};
        }

        bool ray_plane_intersection(const ray& r, const plane& p, vec3& outPoint)
        {
            const f32 denom = dot(p.normal, r.direction);

            if (std::abs(denom) < 1e-6f)
            {
                return false;
            }

            const f32 t = -(dot(p.normal, r.origin) + p.offset) / denom;

            if (t < 0.f)
            {
                return false;
            }

            outPoint = r.origin + r.direction * t;
            return true;
        }

        f32 distance_to_segment(const vec2& p, const vec2& a, const vec2& b)
        {
            const vec2 ab = b - a;
            const f32 len2 = length2(ab);

            if (len2 < 1e-8f)
            {
                return length(p - a);
            }

            const f32 t = max(0.f, min(1.f, dot(p - a, ab) / len2));
            return length(p - (a + ab * t));
        }

        bool point_in_quad(const vec2& p, const vec2 (&corners)[4])
        {
            f32 sign = 0.f;

            for (u32 i = 0; i < 4; ++i)
            {
                const vec2& a = corners[i];
                const vec2& b = corners[(i + 1) % 4];

                const f32 cross = (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);

                if (cross != 0.f)
                {
                    if (sign == 0.f)
                    {
                        sign = cross;
                    }
                    else if ((sign > 0.f) != (cross > 0.f))
                    {
                        return false;
                    }
                }
            }

            return true;
        }

        f32 compute_gizmo_scale(const mat4& viewProj, const vec3& pivot, f32 viewportHeight, f32 desiredPixels)
        {
            const vec4 clip = viewProj * vec4{pivot.x, pivot.y, pivot.z, 1.f};

            if (clip.w <= 0.f)
            {
                return 1.f;
            }

            // clip.w is the view-space depth, and at(1, 1) is the vertical focal length. Together they give the world
            // size covered by a single pixel at the pivot's depth.
            const f32 worldPerPixel = (2.f * clip.w / viewProj.at(1, 1)) / max(1.f, viewportHeight);

            return desiredPixels * worldPerPixel;
        }

        struct gizmo_canvas
        {
            ::oblo::ui::context* uiCtx{};
            ImDrawList* drawList{};

            static ::oblo::ui::color to_color(ImU32 abgr) noexcept
            {
                return {
                    f32(abgr & 0xFFu) / 255.f,
                    f32((abgr >> 8) & 0xFFu) / 255.f,
                    f32((abgr >> 16) & 0xFFu) / 255.f,
                    f32((abgr >> 24) & 0xFFu) / 255.f,
                };
            }

            void add_line(vec2 from, vec2 to, ImU32 color, f32 thickness) const
            {
                if (uiCtx)
                {
                    uiCtx->draw_line(from, to, to_color(color), thickness, 50.f);
                }
                else if (drawList)
                {
                    drawList->AddLine({from.x, from.y}, {to.x, to.y}, color, thickness);
                }
            }

            void add_triangle_filled(vec2 p0, vec2 p1, vec2 p2, ImU32 color) const
            {
                if (uiCtx)
                {
                    uiCtx->draw_triangle(p0, p1, p2, to_color(color), 50.f);
                }
                else if (drawList)
                {
                    drawList->AddTriangleFilled({p0.x, p0.y}, {p1.x, p1.y}, {p2.x, p2.y}, color);
                }
            }

            void add_quad_filled(const vec2 (&corners)[4], ImU32 color) const
            {
                if (uiCtx)
                {
                    const auto c = to_color(color);
                    uiCtx->draw_triangle(corners[0], corners[1], corners[2], c, 50.f);
                    uiCtx->draw_triangle(corners[0], corners[2], corners[3], c, 50.f);
                }
                else if (drawList)
                {
                    drawList->AddQuadFilled({corners[0].x, corners[0].y},
                        {corners[1].x, corners[1].y},
                        {corners[2].x, corners[2].y},
                        {corners[3].x, corners[3].y},
                        color);
                }
            }

            void add_rect_filled(vec2 mn, vec2 mx, ImU32 color) const
            {
                if (uiCtx)
                {
                    ::oblo::ui::draw_command cmd{};
                    cmd.kind = ::oblo::ui::draw_command_kind::rect;
                    cmd.fill = to_color(color);
                    cmd.rect = {.bounds = {mn.x, mn.y, mx.x - mn.x, mx.y - mn.y}};
                    uiCtx->add_draw_command(cmd, 50.f);
                }
                else if (drawList)
                {
                    drawList->AddRectFilled({mn.x, mn.y}, {mx.x, mx.y}, color);
                }
            }

            void add_polyline_closed(span<const vec2> pts, ImU32 color, f32 thickness) const
            {
                if (pts.size() < 2)
                {
                    return;
                }
                if (uiCtx)
                {
                    const auto c = to_color(color);
                    for (usize i = 0; i < pts.size(); ++i)
                    {
                        uiCtx->draw_line(pts[i], pts[(i + 1) % pts.size()], c, thickness, 50.f);
                    }
                }
                else if (drawList)
                {
                    ImVec2 tmp[64];
                    const usize n = min<usize>(pts.size(), 64);
                    for (usize i = 0; i < n; ++i)
                    {
                        tmp[i] = {pts[i].x, pts[i].y};
                    }
                    drawList->AddPolyline(tmp, int(n), color, ImDrawFlags_Closed, thickness);
                }
            }

            void add_text(vec2 pos, ImU32 color, string_view text) const
            {
                if (uiCtx)
                {
                    uiCtx->draw_text(pos, text, to_color(color), {}, 0, 51.f);
                }
                else if (drawList)
                {
                    drawList->AddText({pos.x, pos.y}, color, text.data(), text.data() + text.size());
                }
            }

            bool mouse_clicked_left() const
            {
                return uiCtx ? uiCtx->mouse_clicked_this_frame(mouse_key::left)
                             : ImGui::IsMouseClicked(ImGuiMouseButton_Left);
            }

            bool mouse_down_left() const
            {
                return uiCtx ? uiCtx->mouse_down_this_frame(mouse_key::left)
                             : ImGui::IsMouseDown(ImGuiMouseButton_Left);
            }

            bool shift_down() const
            {
                return uiCtx ? (uiCtx->key_down(keyboard_key::left_shift) || uiCtx->key_down(keyboard_key::right_shift))
                             : ImGui::IsKeyDown(ImGuiKey_LeftShift);
            }
        };

        void draw_arrow(const gizmo_canvas& canvas, vec2 from, vec2 to, ImU32 color, f32 thickness, f32 headSize)
        {
            canvas.add_line(from, to, color, thickness);

            const vec2 dir = to - from;
            const f32 len = length(dir);

            if (len < headSize * 2.f)
            {
                return;
            }

            const vec2 n = dir / len;
            const vec2 p = vec2{-n.y, n.x};
            const vec2 tip = to;
            const vec2 base = to - n * headSize;
            const vec2 halfWidth = p * headSize * .5f;

            canvas.add_triangle_filled(tip, base + halfWidth, base - halfWidth, color);
        }

        void draw_ring(const gizmo_canvas& canvas,
            const mat4& viewProj,
            vec2 origin,
            vec2 size,
            const vec3& center,
            const vec3& normal,
            f32 radius,
            ImU32 color,
            f32 thickness,
            u32 segments)
        {
            constexpr u32 MaxSegments = 64;
            segments = min<u32>(segments, MaxSegments);

            vec3 u = normalize(cross(normal, vec3{.y = 1.f}));

            if (length2(u) < 1e-6f)
            {
                u = normalize(cross(normal, vec3{.x = 1.f}));
            }

            const vec3 v = normalize(cross(normal, u));

            vec2 points[MaxSegments];

            for (u32 i = 0; i < segments; ++i)
            {
                const f32 angle = f32(i) / f32(segments) * 2.f * pi;
                const vec3 pointOnRing = center + u * (std::cos(angle) * radius) + v * (std::sin(angle) * radius);
                points[i] = world_to_screen(viewProj, origin, size, pointOnRing);
            }

            canvas.add_polyline_closed({points, segments}, color, thickness);
        }

        void draw_quad(const gizmo_canvas& canvas, const vec2 (&corners)[4], ImU32 color)
        {
            canvas.add_quad_filled(corners, color);
        }

        struct trs
        {
            vec3 position;
            quaternion rotation;
            vec3 scale;
        };

        enum class gizmo_handle_type : u8
        {
            none,
            axis_x,
            axis_y,
            axis_z,
            plane_xy,
            plane_xz,
            plane_yz,
            ring_x,
            ring_y,
            ring_z,
            ring_view,
            center,
        };

        struct gizmo_drag_state
        {
            bool active{};
            bool isJoint{};
            u32 jointIndex{};
            gizmo_handle_type handle{};

            // World-space transform at drag start.
            vec3 startPosition{};
            quaternion startRotation{};
            vec3 startScale{};

            // Local-space transform at drag start.
            vec3 startLocalPosition{};
            quaternion startLocalRotation{};
            vec3 startLocalScale{};

            // Drag plane and grab point.
            vec3 startPivot{};
            vec3 startGrabPoint{};
            vec3 dragPlaneNormal{};

            // Handles specific data.
            vec3 axisDir{};
            vec3 axisDir2{};
            vec3 basisU{};
            vec3 basisV{};
            f32 startAngle{};
            f32 referenceLength{};
        };

        struct gizmo_frame
        {
            vec2 origin;
            vec2 size;
            mat4 viewProj;
            mat4 invViewProj;
            vec3 cameraPosition;
            vec3 cameraForward;
            vec3 pivot;
            f32 pixelsToWorld;
            vec2 mouse;
            gizmo_canvas drawList;
        };

        vec2 project_point(const gizmo_frame& frame, const vec3& p)
        {
            return world_to_screen(frame.viewProj, frame.origin, frame.size, p);
        }

        ray get_mouse_ray(const gizmo_frame& frame)
        {
            return screen_to_world_ray(frame.invViewProj, frame.origin, frame.size, frame.mouse);
        }

        constexpr bool is_axis(gizmo_handle_type h)
        {
            return h >= gizmo_handle_type::axis_x && h <= gizmo_handle_type::axis_z;
        }

        constexpr bool is_ring(gizmo_handle_type h)
        {
            return h >= gizmo_handle_type::ring_x && h <= gizmo_handle_type::ring_view;
        }

        constexpr u32 axis_index(gizmo_handle_type h)
        {
            OBLO_ASSERT(is_axis(h));
            return u32(h) - u32(gizmo_handle_type::axis_x);
        }

        constexpr u32 ring_axis_index(gizmo_handle_type h)
        {
            OBLO_ASSERT(is_ring(h));
            return u32(h) - u32(gizmo_handle_type::ring_x);
        }

        void handle_axes(gizmo_handle_type h, u32& outA, u32& outB)
        {
            switch (h)
            {
            case gizmo_handle_type::plane_xy:
                outA = 0;
                outB = 1;
                break;
            case gizmo_handle_type::plane_xz:
                outA = 0;
                outB = 2;
                break;
            case gizmo_handle_type::plane_yz:
                outA = 1;
                outB = 2;
                break;
            default:
                unreachable();
            }
        }

        vec3 axis_end(const gizmo_frame& frame, u32 axis)
        {
            return frame.pivot + AxisDirections[axis] * (frame.pixelsToWorld * AxisLengthPixels);
        }

        f32 plane_size(const gizmo_frame& frame)
        {
            return frame.pixelsToWorld * PlaneSizePixels;
        }

        gizmo_handle_type pick_translation_handle(const gizmo_frame& frame)
        {
            f32 bestDist = HandlePickThreshold;
            gizmo_handle_type best = gizmo_handle_type::none;

            for (u32 i = 0; i < AxisCount; ++i)
            {
                const f32 dist = distance_to_segment(frame.mouse,
                    project_point(frame, frame.pivot),
                    project_point(frame, axis_end(frame, i)));

                if (dist < bestDist)
                {
                    bestDist = dist;
                    best = gizmo_handle_type(u32(gizmo_handle_type::axis_x) + i);
                }
            }

            if (best != gizmo_handle_type::none)
            {
                return best;
            }

            const f32 planeSizeWorld = plane_size(frame);

            f32 bestScore = std::numeric_limits<f32>::lowest();

            for (u32 i = 0; i < AxisCount; ++i)
            {
                const u32 j = (i + 1) % AxisCount;

                const vec2 corners[4] = {
                    project_point(frame, frame.pivot),
                    project_point(frame, frame.pivot + AxisDirections[i] * planeSizeWorld),
                    project_point(frame, frame.pivot + (AxisDirections[i] + AxisDirections[j]) * planeSizeWorld),
                    project_point(frame, frame.pivot + AxisDirections[j] * planeSizeWorld),
                };

                if (!point_in_quad(frame.mouse, corners))
                {
                    continue;
                }

                // Plane normal is the axis not used by this plane.
                const vec3 normal = cross(AxisDirections[i], AxisDirections[j]);

                const f32 score = std::abs(dot(normal, frame.cameraForward));

                if (score > bestScore)
                {
                    bestScore = score;

                    switch (i)
                    {
                    case 0:
                        best = gizmo_handle_type::plane_xy;
                        break;
                    case 1:
                        best = gizmo_handle_type::plane_yz;
                        break;
                    default:
                        best = gizmo_handle_type::plane_xz;
                        break;
                    }
                }
            }

            return best;
        }

        void ring_screen_points(const gizmo_frame& frame,
            const vec3& center,
            const vec3& normal,
            f32 radius,
            vec2 (&outPoints)[RingSegments])
        {
            vec3 u = normalize(cross(normal, vec3{.y = 1.f}));

            if (length2(u) < 1e-6f)
            {
                u = normalize(cross(normal, vec3{.x = 1.f}));
            }

            const vec3 v = normalize(cross(normal, u));

            for (u32 i = 0; i < RingSegments; ++i)
            {
                const f32 angle = f32(i) / RingSegments * 2.f * pi;
                const vec3 p = center + u * (std::cos(angle) * radius) + v * (std::sin(angle) * radius);
                outPoints[i] = project_point(frame, p);
            }
        }

        f32 ring_distance(const gizmo_frame& frame, const vec3& center, const vec3& normal, f32 radius)
        {
            vec2 points[RingSegments];
            ring_screen_points(frame, center, normal, radius, points);

            f32 best = FLT_MAX;

            for (u32 i = 0; i < RingSegments; ++i)
            {
                best = min(best, distance_to_segment(frame.mouse, points[i], points[(i + 1) % RingSegments]));
            }

            return best;
        }

        gizmo_handle_type pick_rotation_handle(const gizmo_frame& frame)
        {
            const f32 radius = frame.pixelsToWorld * RingRadiusPixels;

            f32 bestDist = HandlePickThreshold;
            gizmo_handle_type best = gizmo_handle_type::none;

            for (u32 i = 0; i < AxisCount; ++i)
            {
                const f32 dist = ring_distance(frame, frame.pivot, AxisDirections[i], radius);

                if (dist < bestDist)
                {
                    bestDist = dist;
                    best = gizmo_handle_type(u32(gizmo_handle_type::ring_x) + i);
                }
            }

            const f32 viewDist =
                ring_distance(frame, frame.pivot, normalize(frame.cameraPosition - frame.pivot), radius);

            if (viewDist < bestDist)
            {
                best = gizmo_handle_type::ring_view;
            }

            return best;
        }

        gizmo_handle_type pick_scale_handle(const gizmo_frame& frame)
        {
            f32 bestDist = HandlePickThreshold;
            gizmo_handle_type best = gizmo_handle_type::none;

            for (u32 i = 0; i < AxisCount; ++i)
            {
                const f32 dist = distance_to_segment(frame.mouse,
                    project_point(frame, frame.pivot),
                    project_point(frame, axis_end(frame, i)));

                if (dist < bestDist)
                {
                    bestDist = dist;
                    best = gizmo_handle_type(u32(gizmo_handle_type::axis_x) + i);
                }
            }

            if (best != gizmo_handle_type::none)
            {
                return best;
            }

            if (length(project_point(frame, frame.pivot) - frame.mouse) < ScaleBoxSizePixels)
            {
                return gizmo_handle_type::center;
            }

            return gizmo_handle_type::none;
        }

        void begin_drag(gizmo_drag_state& drag,
            gizmo_handle_type handle,
            bool isJoint,
            u32 jointIndex,
            const gizmo_frame& frame,
            const trs& world,
            const trs& local,
            const vec3& planeNormal,
            const vec3& axisDir,
            const vec3& axisDir2,
            f32 referenceLength)
        {
            drag = {
                .active = true,
                .isJoint = isJoint,
                .jointIndex = jointIndex,
                .handle = handle,
                .startPosition = world.position,
                .startRotation = world.rotation,
                .startScale = world.scale,
                .startLocalPosition = local.position,
                .startLocalRotation = local.rotation,
                .startLocalScale = local.scale,
                .startPivot = frame.pivot,
                .dragPlaneNormal = planeNormal,
                .axisDir = axisDir,
                .axisDir2 = axisDir2,
                .referenceLength = referenceLength,
            };

            const plane p{planeNormal, -dot(planeNormal, frame.pivot)};

            if (!ray_plane_intersection(get_mouse_ray(frame), p, drag.startGrabPoint))
            {
                drag.startGrabPoint = frame.pivot;
            }
        }

        void end_drag(gizmo_drag_state& drag, viewport_component* viewport)
        {
            drag = {};

            if (viewport)
            {
                viewport->picking.state = picking_request::state::none;
            }
        }

        // Runs the translation gizmo interaction. Returns true while hovering or dragging, and fills out with the new
        // local transform while dragging.
        bool manipulate_translation(gizmo_drag_state& drag,
            gizmo_handle_type& hovered,
            const gizmo_frame& frame,
            bool isJoint,
            u32 jointIndex,
            const trs& world,
            const trs& local,
            trs& out)
        {
            out.rotation = local.rotation;
            out.scale = local.scale;

            if (drag.active)
            {
                if (drag.isJoint != isJoint || drag.jointIndex != jointIndex)
                {
                    return false;
                }

                const plane p{drag.dragPlaneNormal, -dot(drag.dragPlaneNormal, drag.startPivot)};
                vec3 currentPoint;

                if (ray_plane_intersection(get_mouse_ray(frame), p, currentPoint))
                {
                    const vec3 delta = currentPoint - drag.startGrabPoint;
                    const vec3 worldDelta = is_axis(drag.handle) ? drag.axisDir * dot(delta, drag.axisDir) : delta;

                    const quaternion toLocal = drag.startLocalRotation * inverse(drag.startRotation);

                    out.position = drag.startLocalPosition + transform(toLocal, worldDelta);
                }
                else
                {
                    out.position = drag.startLocalPosition;
                }

                return true;
            }

            hovered = pick_translation_handle(frame);

            if (hovered != gizmo_handle_type::none && frame.drawList.mouse_clicked_left())
            {
                if (is_axis(hovered))
                {
                    const vec3 planeNormal = normalize(frame.cameraPosition - frame.pivot);

                    begin_drag(drag,
                        hovered,
                        isJoint,
                        jointIndex,
                        frame,
                        world,
                        local,
                        planeNormal,
                        AxisDirections[axis_index(hovered)],
                        {},
                        0.f);
                }
                else
                {
                    u32 a;
                    u32 b;
                    handle_axes(hovered, a, b);

                    const vec3 planeNormal = normalize(cross(AxisDirections[a], AxisDirections[b]));

                    begin_drag(drag,
                        hovered,
                        isJoint,
                        jointIndex,
                        frame,
                        world,
                        local,
                        planeNormal,
                        AxisDirections[a],
                        AxisDirections[b],
                        0.f);
                }

                out.position = local.position;
                return true;
            }

            return hovered != gizmo_handle_type::none;
        }

        bool manipulate_rotation(gizmo_drag_state& drag,
            gizmo_handle_type& hovered,
            const gizmo_frame& frame,
            bool isJoint,
            u32 jointIndex,
            const trs& world,
            const trs& local,
            trs& out)
        {
            out.position = local.position;
            out.scale = local.scale;

            if (drag.active)
            {
                if (drag.isJoint != isJoint || drag.jointIndex != jointIndex)
                {
                    return false;
                }

                const plane p{drag.axisDir, -dot(drag.axisDir, drag.startPivot)};
                vec3 currentPoint;

                if (ray_plane_intersection(get_mouse_ray(frame), p, currentPoint))
                {
                    const f32 currentAngle = std::atan2(dot(currentPoint - drag.startPivot, drag.basisV),
                        dot(currentPoint - drag.startPivot, drag.basisU));

                    const f32 delta = currentAngle - drag.startAngle;
                    const quaternion newWorldRotation =
                        quaternion::from_axis_angle(drag.axisDir, radians{delta}) * drag.startRotation;

                    out.rotation = normalize(drag.startLocalRotation * inverse(drag.startRotation) * newWorldRotation);
                }
                else
                {
                    out.rotation = drag.startLocalRotation;
                }

                return true;
            }

            hovered = pick_rotation_handle(frame);

            if (hovered != gizmo_handle_type::none && frame.drawList.mouse_clicked_left())
            {
                const vec3 axis = hovered == gizmo_handle_type::ring_view
                    ? normalize(frame.cameraPosition - frame.pivot)
                    : AxisDirections[ring_axis_index(hovered)];

                vec3 u = normalize(cross(axis, vec3{.y = 1.f}));

                if (length2(u) < 1e-6f)
                {
                    u = normalize(cross(axis, vec3{.x = 1.f}));
                }

                const vec3 v = normalize(cross(axis, u));

                begin_drag(drag, hovered, isJoint, jointIndex, frame, world, local, axis, axis, {}, 0.f);

                drag.basisU = u;
                drag.basisV = v;

                const plane p{axis, -dot(axis, frame.pivot)};

                if (ray_plane_intersection(get_mouse_ray(frame), p, drag.startGrabPoint))
                {
                    drag.startAngle = std::atan2(dot(drag.startGrabPoint - drag.startPivot, v),
                        dot(drag.startGrabPoint - drag.startPivot, u));
                }
                else
                {
                    drag.startAngle = 0.f;
                }

                out.rotation = local.rotation;
                return true;
            }

            return hovered != gizmo_handle_type::none;
        }

        bool manipulate_scale(gizmo_drag_state& drag,
            gizmo_handle_type& hovered,
            const gizmo_frame& frame,
            bool isJoint,
            u32 jointIndex,
            const trs& world,
            const trs& local,
            trs& out)
        {
            out.position = local.position;
            out.rotation = local.rotation;

            if (drag.active)
            {
                if (drag.isJoint != isJoint || drag.jointIndex != jointIndex)
                {
                    return false;
                }

                const plane p{drag.dragPlaneNormal, -dot(drag.dragPlaneNormal, drag.startPivot)};
                vec3 currentPoint;

                if (ray_plane_intersection(get_mouse_ray(frame), p, currentPoint))
                {
                    const vec3 delta = currentPoint - drag.startGrabPoint;
                    const f32 factor = max(0.01f, 1.f + dot(delta, drag.axisDir) / drag.referenceLength);

                    if (drag.handle == gizmo_handle_type::center)
                    {
                        out.scale = drag.startLocalScale * factor;
                    }
                    else
                    {
                        out.scale = drag.startLocalScale;
                        out.scale[axis_index(drag.handle)] *= factor;
                    }
                }
                else
                {
                    out.scale = drag.startLocalScale;
                }

                return true;
            }

            hovered = pick_scale_handle(frame);

            if (hovered != gizmo_handle_type::none && frame.drawList.mouse_clicked_left())
            {
                const vec3 planeNormal = normalize(frame.cameraPosition - frame.pivot);
                const vec3 axisDir =
                    hovered == gizmo_handle_type::center ? planeNormal : AxisDirections[axis_index(hovered)];

                begin_drag(drag,
                    hovered,
                    isJoint,
                    jointIndex,
                    frame,
                    world,
                    local,
                    planeNormal,
                    axisDir,
                    {},
                    frame.pixelsToWorld * AxisLengthPixels);

                out.scale = local.scale;
                return true;
            }

            return hovered != gizmo_handle_type::none;
        }

        void draw_translation(const gizmo_frame& frame, gizmo_handle_type active, gizmo_handle_type hovered)
        {
            const f32 planeSizeWorld = plane_size(frame);

            for (u32 i = 0; i < AxisCount; ++i)
            {
                const u32 j = (i + 1) % AxisCount;

                gizmo_handle_type handle;
                switch (i)
                {
                case 0:
                    handle = gizmo_handle_type::plane_xy;
                    break;
                case 1:
                    handle = gizmo_handle_type::plane_yz;
                    break;
                default:
                    handle = gizmo_handle_type::plane_xz;
                    break;
                }

                const vec2 corners[4] = {
                    project_point(frame, frame.pivot),
                    project_point(frame, frame.pivot + AxisDirections[i] * planeSizeWorld),
                    project_point(frame, frame.pivot + (AxisDirections[i] + AxisDirections[j]) * planeSizeWorld),
                    project_point(frame, frame.pivot + AxisDirections[j] * planeSizeWorld),
                };

                const bool highlighted = active == handle || hovered == handle;

                const ImU32 color = highlighted ? with_alpha(ActiveColor, PlaneAlpha)
                                                : with_alpha(blend_colors(axis_color(i), axis_color(j)), PlaneAlpha);

                draw_quad(frame.drawList, corners, color);
            }

            for (u32 i = 0; i < AxisCount; ++i)
            {
                const auto handle = gizmo_handle_type(u32(gizmo_handle_type::axis_x) + i);
                const bool highlighted = active == handle || hovered == handle;
                const ImU32 color = highlighted ? (active == handle ? ActiveColor : HoverColor) : axis_color(i);

                draw_arrow(frame.drawList,
                    project_point(frame, frame.pivot),
                    project_point(frame, axis_end(frame, i)),
                    color,
                    AxisThickness,
                    ArrowHeadSize);
            }
        }

        void draw_rotation(const gizmo_frame& frame, gizmo_handle_type active, gizmo_handle_type hovered)
        {
            const f32 radius = frame.pixelsToWorld * RingRadiusPixels;

            for (u32 i = 0; i < AxisCount; ++i)
            {
                const auto handle = gizmo_handle_type(u32(gizmo_handle_type::ring_x) + i);
                const bool highlighted = active == handle || hovered == handle;
                const ImU32 color = highlighted ? (active == handle ? ActiveColor : HoverColor) : axis_color(i);

                draw_ring(frame.drawList,
                    frame.viewProj,
                    frame.origin,
                    frame.size,
                    frame.pivot,
                    AxisDirections[i],
                    radius,
                    color,
                    RingThickness,
                    RingSegments);
            }

            const vec3 viewDir = normalize(frame.cameraPosition - frame.pivot);
            const bool highlighted = active == gizmo_handle_type::ring_view || hovered == gizmo_handle_type::ring_view;
            const ImU32 color =
                highlighted ? (active == gizmo_handle_type::ring_view ? ActiveColor : HoverColor) : ViewRingColor;

            draw_ring(frame.drawList,
                frame.viewProj,
                frame.origin,
                frame.size,
                frame.pivot,
                viewDir,
                radius,
                color,
                RingThickness,
                RingSegments);
        }

        void draw_scale(const gizmo_frame& frame, gizmo_handle_type active, gizmo_handle_type hovered)
        {
            for (u32 i = 0; i < AxisCount; ++i)
            {
                const auto handle = gizmo_handle_type(u32(gizmo_handle_type::axis_x) + i);
                const bool highlighted = active == handle || hovered == handle;
                const ImU32 color = highlighted ? (active == handle ? ActiveColor : HoverColor) : axis_color(i);

                draw_arrow(frame.drawList,
                    project_point(frame, frame.pivot),
                    project_point(frame, axis_end(frame, i)),
                    color,
                    AxisThickness,
                    ArrowHeadSize * .5f);

                const vec2 tip = project_point(frame, axis_end(frame, i));
                frame.drawList.add_rect_filled({tip.x - ScaleBoxSizePixels, tip.y - ScaleBoxSizePixels},
                    {tip.x + ScaleBoxSizePixels, tip.y + ScaleBoxSizePixels},
                    color);
            }

            const vec2 center = project_point(frame, frame.pivot);
            const bool highlighted = active == gizmo_handle_type::center || hovered == gizmo_handle_type::center;
            const ImU32 color = highlighted ? (active == gizmo_handle_type::center ? ActiveColor : HoverColor)
                                            : IM_COL32(120, 120, 120, 220);

            frame.drawList.add_rect_filled({center.x - ScaleBoxSizePixels, center.y - ScaleBoxSizePixels},
                {center.x + ScaleBoxSizePixels, center.y + ScaleBoxSizePixels},
                color);
        }

        void draw_gizmo(
            gizmo_handler::operation op, const gizmo_frame& frame, gizmo_handle_type active, gizmo_handle_type hovered)
        {
            switch (op)
            {
            case gizmo_handler::operation::translation:
                draw_translation(frame, active, hovered);
                break;

            case gizmo_handler::operation::rotation:
                draw_rotation(frame, active, hovered);
                break;

            case gizmo_handler::operation::scale:
                draw_scale(frame, active, hovered);
                break;

            default:
                unreachable();
            }
        }

        void draw_joints(
            const resource_registry& resources, ecs::entity_registry& reg, ecs::entity e, const mat4 viewProj)
        {
            auto* const transformCompPtr = reg.try_get<global_transform_component>(e);
            auto* const skinningChunksPtr = reg.try_get<joint_skinning_transform_chunks_component>(e);

            if (!transformCompPtr || !skinningChunksPtr)
            {
                return;
            }

            global_transform_component& transformComp = *transformCompPtr;
            joint_skinning_transform_chunks_component& skinningChunks = *skinningChunksPtr;

            const skin_component* skinComp = reg.try_get<skin_component>(e);

            resource_ptr<skin> skinPtr;

            if (skinComp)
            {
                skinPtr = resources.get_resource(skinComp->skin);
                skinPtr.load_sync();

                if (!skinPtr.is_successfully_loaded())
                {
                    skinPtr = {};
                }
            }

            dynamic_array<mat4> transforms;
            transforms.resize_default(skinningChunks.numJoints);

            const auto project2d = [&viewProj, pos = ImGui::GetWindowPos(), size = ImGui::GetWindowSize()](
                                       const vec4& p) -> vec2
            {
                const vec4 projected = viewProj * p;
                const vec2 ndc = vec2{projected.x, projected.y} / projected.w;

                return vec2{
                    pos.x + (ndc.x + 1.f) * .5f * size.x,
                    pos.y + (1.f - (ndc.y + 1.f) * .5f) * size.y,
                };
            };

            auto* const drawList = ImGui::GetWindowDrawList();

            string_builder nameBuilder;

            for (u32 jointIndex = 0; jointIndex < skinningChunks.numJoints; ++jointIndex)
            {
                const u32 chunkIndex = jointIndex / joint_pose_component::joints_per_chunk;
                const u32 jointLocalIndex = jointIndex % joint_pose_component::joints_per_chunk;

                const ecs::entity chunkEntity = skinningChunks.chunks[chunkIndex];
                const joint_pose_component* pose = reg.try_get<joint_pose_component>(chunkEntity);

                if (pose)
                {
                    const auto& localPose = pose->localPoses[jointLocalIndex];

                    const mat4 localMatrix =
                        make_transform_matrix(localPose.translation, localPose.rotation, localPose.scale);

                    const u32 parentIndex = pose->parentJointIndices[jointLocalIndex];

                    const mat4* parentTransform = &transformComp.localToWorld;

                    if (parentIndex != joint_pose_component::no_parent)
                    {
                        parentTransform = &transforms[parentIndex];
                    }

                    const mat4 worldMatrix = *parentTransform * localMatrix;
                    transforms[jointIndex] = worldMatrix;

                    const vec2 previousPoint = project2d(*parentTransform * vec4(0, 0, 0, 1));
                    const vec2 nextPoint = project2d(worldMatrix * vec4(0, 0, 0, 1));

                    constexpr f32 jointThickness = 4.f;

                    static constexpr ImU32 colors[13] = {
                        IM_COL32(99, 110, 250, 255),  // Blue (#636EFA)
                        IM_COL32(239, 85, 59, 255),   // Red (#EF553B)
                        IM_COL32(0, 204, 150, 255),   // Green (#00CC96)
                        IM_COL32(171, 99, 250, 255),  // Purple (#AB63FA)
                        IM_COL32(255, 161, 90, 255),  // Orange (#FFA15A)
                        IM_COL32(25, 211, 243, 255),  // Cyan (#19D3F3)
                        IM_COL32(255, 102, 146, 255), // Pink (#FF6692)
                        IM_COL32(182, 232, 128, 255), // Light Green (#B6E880)
                        IM_COL32(255, 151, 255, 255), // Light Pink (#FF97FF)
                        IM_COL32(254, 203, 82, 255),  // Yellow (#FECB52)
                        IM_COL32(31, 119, 180, 255),  // Dark Blue (#1F77B4)
                        IM_COL32(23, 190, 207, 255),  // Teal (#17BECF)
                        IM_COL32(157, 0, 255, 255)    // Violet (#9D00FF)
                    };

                    const auto jointColor = colors[jointIndex % array_size(colors)];

                    drawList->AddLine({previousPoint.x, previousPoint.y},
                        {nextPoint.x, nextPoint.y},
                        jointColor,
                        jointThickness);

                    if (skinPtr)
                    {
                        const vec2 jointDirection = normalize(nextPoint - previousPoint);
                        const vec2 textPos = nextPoint - jointDirection * vec2{16.f, 16.f};

                        nameBuilder.clear().format("{} [{}]", skinPtr->jointNames[jointIndex], jointIndex);
                        drawList->AddText({textPos.x, textPos.y}, jointColor, nameBuilder.begin(), nameBuilder.end());
                    }
                }
            }
        }
    }

    struct gizmo_handler::impl
    {
        u32 id{};
        operation op{};
        ::oblo::ui::context* uiCtx{};
        gizmo_drag_state drag{};
        gizmo_handle_type hovered{};

        placement_collision collision;
        aabb shapeAabb;
        bool collisionReady{};
        bool hasShape{};
    };

    gizmo_handler::gizmo_handler() = default;

    gizmo_handler::~gizmo_handler() = default;

    void gizmo_handler::init()
    {
        m_impl = allocate_unique<impl>();
    }

    void gizmo_handler::set_id(u32 id)
    {
        m_impl->id = id;
    }

    void gizmo_handler::set_ui_context(::oblo::ui::context* ctx)
    {
        m_impl->uiCtx = ctx;
    }

    gizmo_handler::operation gizmo_handler::get_operation() const
    {
        return m_impl->op;
    }

    void gizmo_handler::set_operation(operation op)
    {
        m_impl->op = op;
    }

    bool gizmo_handler::handle(const resource_registry& resources,
        ecs::entity_registry& reg,
        span<const ecs::entity> entities,
        vec2 origin,
        vec2 size,
        const ecs::entity cameraEntity,
        viewport_component* viewport)
    {
        if (!cameraEntity)
        {
            OBLO_ASSERT(cameraEntity);
            return false;
        }

        if (entities.size() != 1)
        {
            return false;
        }

        const auto e = entities[0];

        // TODO (#60): Maybe ignore all editor entities?
        if (e == cameraEntity)
        {
            return false;
        }

        if (!reg.contains(e))
        {
            return false;
        }

        const auto [view, projection] = [&reg, cameraEntity, size]() -> pair<mat4, mat4>
        {
            const auto& [camera, cameraWorld] = reg.get<camera_component, global_transform_component>(cameraEntity);

            const mat4 view = inverse(cameraWorld.localToWorld).assert_value_or(mat4::identity());

            const f32 ratio = f32(size.y) / size.x;

            mat4 projection = make_perspective_matrix(camera.fovy, ratio, camera.near, camera.far);

            // Flip Y to change handedness
            projection.at(1, 1) = -projection.at(1, 1);

            return {view, projection};
        }();

        const mat4 viewProj = projection * view;
        const mat4 invViewProj = inverse(viewProj).assert_value_or(mat4::identity());

        const auto& cameraWorld = reg.get<global_transform_component>(cameraEntity);

        const vec3 cameraPosition = {
            cameraWorld.localToWorld.columns[3].x,
            cameraWorld.localToWorld.columns[3].y,
            cameraWorld.localToWorld.columns[3].z,
        };

        const vec3 cameraForward = {
            cameraWorld.localToWorld.columns[2].x,
            cameraWorld.localToWorld.columns[2].y,
            cameraWorld.localToWorld.columns[2].z,
        };

        const vec2 mouse =
            m_impl->uiCtx ? m_impl->uiCtx->mouse_position() : vec2{ImGui::GetMousePos().x, ImGui::GetMousePos().y};
        const gizmo_canvas drawList{m_impl->uiCtx, m_impl->uiCtx ? nullptr : ImGui::GetWindowDrawList()};

        m_impl->hovered = gizmo_handle_type::none;

        bool interacting = false;

        const auto endDrag = [this, viewport]
        {
            end_drag(m_impl->drag, viewport);
            m_impl->collisionReady = false;
            m_impl->hasShape = false;
        };

        if (reg.has<joint_pose_component, joint_skinning_transform_component>(e))
        {
            if (m_impl->drag.active && !m_impl->drag.isJoint)
            {
                endDrag();
            }

            auto&& [poseComp, jointTransforms] = reg.get<joint_pose_component, joint_skinning_transform_component>(e);

            static_assert(
                joint_pose_component::joints_per_chunk == joint_skinning_transform_component::joints_per_chunk);

            for (u32 jointIndex = 0; jointIndex < joint_pose_component::joints_per_chunk; ++jointIndex)
            {
                mat4 globalJointTransform = jointTransforms.jointMatrices[jointIndex] *
                    inverse(poseComp.invBindPoses[jointIndex]).value_or(mat4::identity());

                vec3 worldPosition;
                quaternion worldRotation;
                vec3 worldScale;

                if (!decompose_matrix(globalJointTransform, worldPosition, worldRotation, worldScale))
                {
                    continue;
                }

                const auto& localPose = poseComp.localPoses[jointIndex];

                const trs world{worldPosition, worldRotation, worldScale};
                const trs local{localPose.translation, localPose.rotation, localPose.scale};

                const vec3 pivot = worldPosition;

                const gizmo_frame frame{
                    .origin = origin,
                    .size = size,
                    .viewProj = viewProj,
                    .invViewProj = invViewProj,
                    .cameraPosition = cameraPosition,
                    .cameraForward = cameraForward,
                    .pivot = pivot,
                    .pixelsToWorld = compute_gizmo_scale(viewProj, pivot, size.y, 1.f),
                    .mouse = mouse,
                    .drawList = drawList,
                };

                trs out;

                switch (m_impl->op)
                {
                case operation::translation:
                    interacting |= manipulate_translation(m_impl->drag,
                        m_impl->hovered,
                        frame,
                        true,
                        jointIndex,
                        world,
                        local,
                        out);
                    break;

                case operation::rotation:
                    interacting |=
                        manipulate_rotation(m_impl->drag, m_impl->hovered, frame, true, jointIndex, world, local, out);
                    break;

                case operation::scale:
                    interacting |=
                        manipulate_scale(m_impl->drag, m_impl->hovered, frame, true, jointIndex, world, local, out);
                    break;

                default:
                    unreachable();
                }

                const gizmo_handle_type active =
                    m_impl->drag.active && m_impl->drag.isJoint && m_impl->drag.jointIndex == jointIndex
                    ? m_impl->drag.handle
                    : gizmo_handle_type::none;

                draw_gizmo(m_impl->op, frame, active, m_impl->hovered);

                if (m_impl->drag.active && m_impl->drag.isJoint && m_impl->drag.jointIndex == jointIndex)
                {
                    poseComp.localPoses[jointIndex].translation = out.position;
                    poseComp.localPoses[jointIndex].rotation = out.rotation;
                    poseComp.localPoses[jointIndex].scale = out.scale;
                    reg.notify(e);
                }
            }

            if (auto* const parent = reg.try_get<parent_component>(e))
            {
                draw_joints(resources, reg, parent->parent, projection * view);
            }
        }

        if (reg.has<joint_skinning_transform_chunks_component>(e))
        {
            draw_joints(resources, reg, e, projection * view);
        }

        if (!interacting &&
            reg.has<position_component, rotation_component, scale_component, global_transform_component>(e))
        {
            if (m_impl->drag.active && m_impl->drag.isJoint)
            {
                endDrag();
            }

            auto&& [positionComp, rotationComp, scaleComp, transformComp] =
                reg.get<position_component, rotation_component, scale_component, global_transform_component>(e);

            vec3 worldPosition;
            quaternion worldRotation;
            vec3 worldScale;

            if (!decompose_matrix(transformComp.localToWorld, worldPosition, worldRotation, worldScale))
            {
                worldPosition = {
                    transformComp.localToWorld.columns[3].x,
                    transformComp.localToWorld.columns[3].y,
                    transformComp.localToWorld.columns[3].z,
                };
                worldRotation = rotationComp.value;
                worldScale = scaleComp.value;
            }

            const trs world{worldPosition, worldRotation, worldScale};
            const trs local{positionComp.value, rotationComp.value, scaleComp.value};

            const vec3 pivot = worldPosition;

            const gizmo_frame frame{
                .origin = origin,
                .size = size,
                .viewProj = viewProj,
                .invViewProj = invViewProj,
                .cameraPosition = cameraPosition,
                .cameraForward = cameraForward,
                .pivot = pivot,
                .pixelsToWorld = compute_gizmo_scale(viewProj, pivot, size.y, 1.f),
                .mouse = mouse,
                .drawList = drawList,
            };

            trs out = local;

            switch (m_impl->op)
            {
            case operation::translation:
                interacting |=
                    manipulate_translation(m_impl->drag, m_impl->hovered, frame, false, 0, world, local, out);
                break;

            case operation::rotation:
                interacting |= manipulate_rotation(m_impl->drag, m_impl->hovered, frame, false, 0, world, local, out);
                break;

            case operation::scale:
                interacting |= manipulate_scale(m_impl->drag, m_impl->hovered, frame, false, 0, world, local, out);
                break;

            default:
                unreachable();
            }

            const gizmo_handle_type active =
                m_impl->drag.active && !m_impl->drag.isJoint ? m_impl->drag.handle : gizmo_handle_type::none;

            draw_gizmo(m_impl->op, frame, active, m_impl->hovered);

            if (m_impl->drag.active && !m_impl->drag.isJoint)
            {
                if (m_impl->op == operation::translation)
                {
                    const bool collisionAware = drawList.shift_down();

                    if (collisionAware && !m_impl->collisionReady)
                    {
                        // Build a BVH once to speed up the collison
                        m_impl->collisionReady = true;

                        dynamic_array<ecs::entity> excluded;
                        collect_entity_and_descendants(reg, e, excluded);

                        m_impl->collision.build(resources, reg, excluded);
                        m_impl->hasShape = false;

                        aabb bounds = aabb::make_invalid();

                        for (const ecs::entity descendant : excluded)
                        {
                            if (const mesh_component* const meshComp = reg.try_get<mesh_component>(descendant))
                            {
                                auto meshRes = resources.get_resource(meshComp->mesh);

                                if (meshRes)
                                {
                                    // Sync loading definitely not ideal, rater we should build the bounds
                                    // asynchronously
                                    meshRes.load_sync();

                                    if (meshRes.is_successfully_loaded() && is_valid(meshRes->get_aabb()))
                                    {
                                        // Get the global transform without the translation to transform the aabb
                                        mat4 m = mat4::identity();

                                        const global_transform_component* t =
                                            reg.try_get<global_transform_component>(descendant);

                                        if (t)
                                        {
                                            m = t->localToWorld;
                                            m.columns[3] = {0.f, 0.f, 0.f, 1.f};
                                        }

                                        const aabb current = transform_affine(meshRes->get_aabb(), m);

                                        bounds = extend(bounds, current);
                                        m_impl->hasShape = true;
                                    }
                                }
                            }
                        }

                        m_impl->shapeAabb = bounds;
                    }

                    if (collisionAware && m_impl->hasShape && !m_impl->collision.empty())
                    {
                        const vec3 candidatePosition =
                            m_impl->drag.startPosition + (out.position - m_impl->drag.startLocalPosition);

                        const aabb query{
                            .min = m_impl->shapeAabb.min + candidatePosition,
                            .max = m_impl->shapeAabb.max + candidatePosition,
                        };

                        const aabb resolved = m_impl->collision.resolve(query);
                        const vec3 correction = resolved.min - query.min;

                        out.position = out.position + correction;
                    }
                }

                positionComp.value = out.position;
                rotationComp.value = out.rotation;
                scaleComp.value = out.scale;
                reg.notify(e);
            }
        }

        if (m_impl->drag.active && !drawList.mouse_down_left())
        {
            endDrag();
        }

        return interacting || m_impl->drag.active;
    }
}
