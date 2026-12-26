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
#include <oblo/graphics/components/fog_volume_component.hpp>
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

        constexpr ui::color rgba8(u8 r, u8 g, u8 b, u8 a = 255)
        {
            return {f32(r) / 255.f, f32(g) / 255.f, f32(b) / 255.f, f32(a) / 255.f};
        }

        constexpr ui::color ActiveColor = rgba8(255, 200, 60, 255);
        constexpr ui::color HoverColor = rgba8(255, 255, 255, 255);
        constexpr ui::color ViewRingColor = rgba8(255, 255, 255, 160);
        constexpr f32 PlaneAlpha = 80.f / 255.f;

        ui::color axis_color(u32 axis)
        {
            switch (axis)
            {
            case 0:
                return colors::red;
            case 1:
                return colors::green;
            case 2:
                return colors::blue;
            default:
                unreachable();
            }
        }

        constexpr ui::color with_alpha(ui::color c, f32 alpha)
        {
            return {c.r, c.g, c.b, alpha};
        }

        constexpr ui::color blend_colors(ui::color a, ui::color b)
        {
            return {(a.r + b.r) * 0.5f, (a.g + b.g) * 0.5f, (a.b + b.b) * 0.5f, 1.f};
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

        bool is_in_front_of_camera(const mat4& viewProj, const vec3& p)
        {
            const vec4 clip = viewProj * vec4{p.x, p.y, p.z, 1.f};
            return clip.w > 1e-4f;
        }

        f32 compute_gizmo_scale(
            const mat4& viewProj, f32 focalLength, const vec3& pivot, f32 viewportHeight, f32 desiredPixels)
        {
            const vec4 clip = viewProj * vec4{pivot.x, pivot.y, pivot.z, 1.f};

            if (clip.w <= 0.f || focalLength <= 0.f)
            {
                return 1.f;
            }

            // clip.w is the view-space depth, and focalLength is projection.at(1, 1). Together they give the world
            // size covered by a single pixel at the pivot's depth.
            const f32 worldPerPixel = (2.f * clip.w / focalLength) / max(1.f, viewportHeight);

            return desiredPixels * worldPerPixel;
        }

        struct gizmo_canvas
        {
            ui::context* uiCtx{};
            ui::rect clipRect{};

            void add_line(vec2 from, vec2 to, ui::color color, f32 thickness) const
            {
                if (uiCtx)
                {
                    uiCtx->draw_line(from, to, color, thickness, &clipRect);
                }
            }

            void add_triangle_filled(vec2 p0, vec2 p1, vec2 p2, ui::color color) const
            {
                if (uiCtx)
                {
                    uiCtx->draw_triangle(p0, p1, p2, color, &clipRect);
                }
            }

            void add_quad_filled(const vec2 (&corners)[4], ui::color color) const
            {
                if (uiCtx)
                {
                    uiCtx->draw_triangle(corners[0], corners[1], corners[2], color, &clipRect);
                    uiCtx->draw_triangle(corners[0], corners[2], corners[3], color, &clipRect);
                }
            }

            void add_rect_filled(vec2 mn, vec2 mx, ui::color color) const
            {
                if (uiCtx)
                {
                    ui::draw_command cmd{};
                    cmd.kind = ui::draw_command_kind::rect;
                    cmd.fill = color;
                    cmd.rect = {.bounds = {mn.x, mn.y, mx.x - mn.x, mx.y - mn.y}};
                    uiCtx->add_draw_command(cmd, &clipRect);
                }
            }

            void add_polyline_closed(span<const vec2> pts, ui::color color, f32 thickness) const
            {
                if (pts.size() < 2 || !uiCtx)
                {
                    return;
                }
                for (usize i = 0; i < pts.size(); ++i)
                {
                    uiCtx->draw_line(pts[i], pts[(i + 1) % pts.size()], color, thickness, &clipRect);
                }
            }

            void add_text(vec2 pos, ui::color color, string_view text) const
            {
                if (uiCtx)
                {
                    uiCtx->draw_text(pos, text, color, {}, 0, &clipRect);
                }
            }

            bool mouse_clicked_left() const
            {
                return uiCtx && uiCtx->mouse_clicked_this_frame(mouse_key::left);
            }

            bool mouse_down_left() const
            {
                return uiCtx && uiCtx->mouse_down_this_frame(mouse_key::left);
            }

            bool shift_down() const
            {
                return uiCtx &&
                    (uiCtx->key_down(keyboard_key::left_shift) || uiCtx->key_down(keyboard_key::right_shift));
            }
        };

        void draw_arrow(const gizmo_canvas& canvas, vec2 from, vec2 to, ui::color color, f32 thickness, f32 headSize)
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

        vec2 clip_to_screen(vec2 origin, vec2 size, const vec4& clip)
        {
            const vec2 ndc = vec2{clip.x, clip.y} / clip.w;

            return {
                origin.x + (ndc.x + 1.f) * .5f * size.x,
                origin.y + (1.f - ndc.y) * .5f * size.y,
            };
        }

        bool clip_line_to_frustum(vec4& a, vec4& b)
        {
            // Reverse-Z clip space frustum: -w <= x <= w, -w <= y <= w, 0 <= z <= w.
            const vec4 d = b - a;

            f32 t0 = 0.f;
            f32 t1 = 1.f;

            const auto clip = [&t0, &t1](f32 p, f32 q) -> bool
            {
                if (std::abs(p) < 1e-8f)
                {
                    return q >= 0.f;
                }

                const f32 r = q / p;

                if (p < 0.f)
                {
                    if (r > t1)
                    {
                        return false;
                    }

                    t0 = max(t0, r);
                }
                else
                {
                    if (r < t0)
                    {
                        return false;
                    }

                    t1 = min(t1, r);
                }

                return true;
            };

            if (!clip(-(d.x + d.w), a.x + a.w) || // left:   x + w >= 0
                !clip(d.x - d.w, a.w - a.x) ||    // right:  w - x >= 0
                !clip(-(d.y + d.w), a.y + a.w) || // bottom: y + w >= 0
                !clip(d.y - d.w, a.w - a.y) ||    // top:    w - y >= 0
                !clip(-d.z, a.z) ||               // far:    z >= 0
                !clip(d.z - d.w, a.w - a.z))      // near:   w - z >= 0
            {
                return false;
            }

            const vec4 newA = a + d * t0;
            const vec4 newB = a + d * t1;
            a = newA;
            b = newB;

            return a.w > 1e-5f && b.w > 1e-5f;
        }

        void draw_fog_volume_bounds(const gizmo_canvas& canvas,
            const mat4& viewProj,
            vec2 origin,
            vec2 size,
            const fog_volume_component& fogVolume,
            const mat4& localToWorld)
        {

            const ui::color color{
                std::clamp(fogVolume.albedo.x, 0.2f, 1.f),
                std::clamp(fogVolume.albedo.y, 0.2f, 1.f),
                std::clamp(fogVolume.albedo.z, 0.2f, 1.f),
                0.8f,
            };

            auto drawSegment = [&](const vec3& localA, const vec3& localB)
            {
                const vec4 worldA = localToWorld * vec4{localA.x, localA.y, localA.z, 1.f};
                const vec4 worldB = localToWorld * vec4{localB.x, localB.y, localB.z, 1.f};

                vec4 clipA = viewProj * worldA;
                vec4 clipB = viewProj * worldB;

                if (!clip_line_to_frustum(clipA, clipB))
                {
                    return;
                }

                const vec2 screenA = clip_to_screen(origin, size, clipA);
                const vec2 screenB = clip_to_screen(origin, size, clipB);

                const vec2 d = screenA - screenB;
                if (dot(d, d) < 1e-3f)
                {
                    return;
                }

                canvas.add_line(screenA, screenB, color, 1.5f);
            };

            if (fogVolume.shape == fog_volume_shape::sphere)
            {
                constexpr u32 segments = 32;
                constexpr f32 radius = 0.5f;
                constexpr f32 step = 2.f * pi / f32(segments);

                for (u32 i = 0; i < segments; ++i)
                {
                    const f32 a0 = f32(i) * step;
                    const f32 a1 = f32(i + 1) * step;
                    const f32 c0 = std::cos(a0) * radius;
                    const f32 s0 = std::sin(a0) * radius;
                    const f32 c1 = std::cos(a1) * radius;
                    const f32 s1 = std::sin(a1) * radius;

                    drawSegment({c0, s0, 0.f}, {c1, s1, 0.f});
                    drawSegment({c0, 0.f, s0}, {c1, 0.f, s1});
                    drawSegment({0.f, c0, s0}, {0.f, c1, s1});
                }

                return;
            }

            constexpr vec3 corners[8] = {
                {-0.5f, -0.5f, -0.5f},
                { 0.5f, -0.5f, -0.5f},
                { 0.5f, -0.5f,  0.5f},
                {-0.5f, -0.5f,  0.5f},
                {-0.5f,  0.5f, -0.5f},
                { 0.5f,  0.5f, -0.5f},
                { 0.5f,  0.5f,  0.5f},
                {-0.5f,  0.5f,  0.5f},
            };

            constexpr u32 edges[12][2] = {
                {0, 1},
                {1, 2},
                {2, 3},
                {3, 0},
                {4, 5},
                {5, 6},
                {6, 7},
                {7, 4},
                {0, 4},
                {1, 5},
                {2, 6},
                {3, 7},
            };

            for (const auto& edge : edges)
            {
                drawSegment(corners[edge[0]], corners[edge[1]]);
            }
        }

        void draw_ring(const gizmo_canvas& canvas,
            const mat4& viewProj,
            vec2 origin,
            vec2 size,
            const vec3& center,
            const vec3& normal,
            f32 radius,
            ui::color color,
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

        void draw_quad(const gizmo_canvas& canvas, const vec2 (&corners)[4], ui::color color)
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

                const ui::color color = highlighted
                    ? with_alpha(ActiveColor, PlaneAlpha)
                    : with_alpha(blend_colors(axis_color(i), axis_color(j)), PlaneAlpha);

                draw_quad(frame.drawList, corners, color);
            }

            for (u32 i = 0; i < AxisCount; ++i)
            {
                const auto handle = gizmo_handle_type(u32(gizmo_handle_type::axis_x) + i);
                const bool highlighted = active == handle || hovered == handle;
                const ui::color color = highlighted ? (active == handle ? ActiveColor : HoverColor) : axis_color(i);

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
                const ui::color color = highlighted ? (active == handle ? ActiveColor : HoverColor) : axis_color(i);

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
            const ui::color color =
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
                const ui::color color = highlighted ? (active == handle ? ActiveColor : HoverColor) : axis_color(i);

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
            const ui::color color = highlighted ? (active == gizmo_handle_type::center ? ActiveColor : HoverColor)
                                                : rgba8(120, 120, 120, 220);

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

        void draw_joints(ui::context* uiCtx,
            vec2 viewportPos,
            vec2 viewportSize,
            const resource_registry& resources,
            ecs::entity_registry& reg,
            ecs::entity e,
            const mat4 viewProj)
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

            const auto project2d = [&viewProj, pos = viewportPos, size = viewportSize](const vec4& p) -> vec2
            {
                const vec4 projected = viewProj * p;
                const vec2 ndc = vec2{projected.x, projected.y} / projected.w;

                return vec2{
                    pos.x + (ndc.x + 1.f) * .5f * size.x,
                    pos.y + (1.f - (ndc.y + 1.f) * .5f) * size.y,
                };
            };

            const gizmo_canvas drawList{uiCtx, {viewportPos.x, viewportPos.y, viewportSize.x, viewportSize.y}};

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

                    static constexpr ui::color colors[13] = {
                        rgba8(99, 110, 250, 255),
                        rgba8(239, 85, 59, 255),
                        rgba8(0, 204, 150, 255),
                        rgba8(171, 99, 250, 255),
                        rgba8(255, 161, 90, 255),
                        rgba8(25, 211, 243, 255),
                        rgba8(255, 102, 146, 255),
                        rgba8(182, 232, 128, 255),
                        rgba8(255, 151, 255, 255),
                        rgba8(254, 203, 82, 255),
                        rgba8(31, 119, 180, 255),
                        rgba8(23, 190, 207, 255),
                        rgba8(157, 0, 255, 255),
                    };

                    const auto jointColor = colors[jointIndex % array_size(colors)];

                    drawList.add_line(previousPoint, nextPoint, jointColor, jointThickness);

                    if (skinPtr)
                    {
                        const vec2 jointDirection = normalize(nextPoint - previousPoint);
                        const vec2 textPos = nextPoint - jointDirection * vec2{16.f, 16.f};

                        nameBuilder.clear().format("{} [{}]", skinPtr->jointNames[jointIndex], jointIndex);
                        drawList.add_text(textPos, jointColor, nameBuilder.view());
                    }
                }
            }
        }
    }

    struct gizmo_handler::impl
    {
        u32 id{};
        operation op{};
        ui::context* uiCtx{};
        gizmo_drag_state drag{};
        gizmo_handle_type hovered{};

        placement_collision collision;
        aabb shapeAabb;
        bool collisionReady{};
        bool hasShape{};
        ecs::entity dragEntity{};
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

    void gizmo_handler::set_ui_context(ui::context* ctx)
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
        viewport_component* viewport,
        transform_commit* outCommit)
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
        const f32 focalLength = std::abs(projection.at(1, 1));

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

        if (!m_impl->uiCtx)
        {
            return false;
        }

        const vec2 mouse = m_impl->uiCtx->mouse_position();
        const gizmo_canvas drawList{m_impl->uiCtx, {origin.x, origin.y, size.x, size.y}};

        m_impl->hovered = gizmo_handle_type::none;

        bool interacting = false;

        const auto endDrag = [this, viewport, &reg, outCommit]
        {
            if (m_impl->drag.active && outCommit && m_impl->dragEntity && reg.contains(m_impl->dragEntity))
            {
                const auto& d = m_impl->drag;
                vec3 afterPos = d.startLocalPosition;
                quaternion afterRot = d.startLocalRotation;
                vec3 afterScale = d.startLocalScale;

                if (d.isJoint)
                {
                    if (const auto* pose = reg.try_get<joint_pose_component>(m_impl->dragEntity))
                    {
                        afterPos = pose->localPoses[d.jointIndex].translation;
                        afterRot = pose->localPoses[d.jointIndex].rotation;
                        afterScale = pose->localPoses[d.jointIndex].scale;
                    }
                }
                else if (reg.has<position_component, rotation_component, scale_component>(m_impl->dragEntity))
                {
                    const auto [p, r, s] =
                        reg.get<position_component, rotation_component, scale_component>(m_impl->dragEntity);
                    afterPos = p.value;
                    afterRot = r.value;
                    afterScale = s.value;
                }

                const bool changed = afterPos != d.startLocalPosition || afterRot.x != d.startLocalRotation.x ||
                    afterRot.y != d.startLocalRotation.y || afterRot.z != d.startLocalRotation.z ||
                    afterRot.w != d.startLocalRotation.w || afterScale != d.startLocalScale;

                if (changed)
                {
                    *outCommit = {
                        .entity = m_impl->dragEntity,
                        .isJoint = d.isJoint,
                        .jointIndex = d.jointIndex,
                        .beforePosition = d.startLocalPosition,
                        .beforeRotation = d.startLocalRotation,
                        .beforeScale = d.startLocalScale,
                        .afterPosition = afterPos,
                        .afterRotation = afterRot,
                        .afterScale = afterScale,
                        .op = m_impl->op,
                    };
                }
            }

            end_drag(m_impl->drag, viewport);
            m_impl->collisionReady = false;
            m_impl->hasShape = false;
            m_impl->dragEntity = {};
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
                const bool pivotVisible = is_in_front_of_camera(viewProj, pivot);

                if (!pivotVisible &&
                    !(m_impl->drag.active && m_impl->drag.isJoint && m_impl->drag.jointIndex == jointIndex))
                {
                    continue;
                }

                const gizmo_frame frame{
                    .origin = origin,
                    .size = size,
                    .viewProj = viewProj,
                    .invViewProj = invViewProj,
                    .cameraPosition = cameraPosition,
                    .cameraForward = cameraForward,
                    .pivot = pivot,
                    .pixelsToWorld = compute_gizmo_scale(viewProj, focalLength, pivot, size.y, 1.f),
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

                if (pivotVisible)
                {
                    draw_gizmo(m_impl->op, frame, active, m_impl->hovered);
                }

                if (m_impl->drag.active && m_impl->drag.isJoint && m_impl->drag.jointIndex == jointIndex)
                {
                    m_impl->dragEntity = e;
                    poseComp.localPoses[jointIndex].translation = out.position;
                    poseComp.localPoses[jointIndex].rotation = out.rotation;
                    poseComp.localPoses[jointIndex].scale = out.scale;
                    reg.notify(e);
                }
            }

            if (auto* const parent = reg.try_get<parent_component>(e))
            {
                draw_joints(m_impl->uiCtx, origin, size, resources, reg, parent->parent, projection * view);
            }
        }

        if (reg.has<joint_skinning_transform_chunks_component>(e))
        {
            draw_joints(m_impl->uiCtx, origin, size, resources, reg, e, projection * view);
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
            const bool pivotVisible = is_in_front_of_camera(viewProj, pivot);

            if (const auto* fogVolume = reg.try_get<fog_volume_component>(e))
            {
                const mat4 localToWorld = make_transform_matrix(worldPosition, worldRotation, worldScale);
                draw_fog_volume_bounds(drawList, viewProj, origin, size, *fogVolume, localToWorld);
            }

            if (pivotVisible || (m_impl->drag.active && !m_impl->drag.isJoint))
            {
                const gizmo_frame frame{
                    .origin = origin,
                    .size = size,
                    .viewProj = viewProj,
                    .invViewProj = invViewProj,
                    .cameraPosition = cameraPosition,
                    .cameraForward = cameraForward,
                    .pivot = pivot,
                    .pixelsToWorld = compute_gizmo_scale(viewProj, focalLength, pivot, size.y, 1.f),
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
                    interacting |=
                        manipulate_rotation(m_impl->drag, m_impl->hovered, frame, false, 0, world, local, out);
                    break;

                case operation::scale:
                    interacting |= manipulate_scale(m_impl->drag, m_impl->hovered, frame, false, 0, world, local, out);
                    break;

                default:
                    unreachable();
                }

                const gizmo_handle_type active =
                    m_impl->drag.active && !m_impl->drag.isJoint ? m_impl->drag.handle : gizmo_handle_type::none;

                if (pivotVisible)
                {
                    draw_gizmo(m_impl->op, frame, active, m_impl->hovered);
                }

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

                    m_impl->dragEntity = e;
                    positionComp.value = out.position;
                    rotationComp.value = out.rotation;
                    scaleComp.value = out.scale;
                    reg.notify(e);
                }
            }
        }

        if (m_impl->drag.active && !drawList.mouse_down_left())
        {
            endDrag();
        }

        return interacting || m_impl->drag.active;
    }
}
