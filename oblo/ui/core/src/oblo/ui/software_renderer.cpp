#include <oblo/ui/software_renderer.hpp>

#include <oblo/core/algorithm/fill.hpp>
#include <oblo/core/utility.hpp>

#include <cmath>

namespace oblo::ui
{
    namespace
    {
        struct clip_bounds
        {
            i32 minX;
            i32 minY;
            i32 maxX;
            i32 maxY;

            bool empty() const noexcept
            {
                return minX >= maxX || minY >= maxY;
            }
        };

        template <typename T>
        constexpr T clamp_value(T v, T lo, T hi) noexcept
        {
            return min(max(v, lo), hi);
        }

        u8 float_to_u8(f32 v) noexcept
        {
            const f32 clamped = v < 0.f ? 0.f : (v > 1.f ? 1.f : v);
            return static_cast<u8>(clamped * 255.f + 0.5f);
        }

        u32 pack_color(u8 r, u8 g, u8 b, u8 a, pixel_format fmt) noexcept
        {
            if (fmt == pixel_format::bgra8)
            {
                return u32(b) | (u32(g) << 8) | (u32(r) << 16) | (u32(a) << 24);
            }

            return u32(r) | (u32(g) << 8) | (u32(b) << 16) | (u32(a) << 24);
        }

        u32 pack_color(const color& c, pixel_format fmt) noexcept
        {
            return pack_color(float_to_u8(c.r), float_to_u8(c.g), float_to_u8(c.b), float_to_u8(c.a), fmt);
        }

        void blend_pixel(u32& dst, u8 sr, u8 sg, u8 sb, f32 alpha, pixel_format fmt) noexcept
        {
            if (alpha <= 0.001f)
            {
                return;
            }

            if (alpha >= 0.999f)
            {
                dst = pack_color(sr, sg, sb, 255, fmt);
                return;
            }

            const u32 a = static_cast<u32>(alpha * 256.f + 0.5f);
            const u32 invA = 256u - a;

            u32 dr, dg, db;

            if (fmt == pixel_format::bgra8)
            {
                db = dst & 0xFFu;
                dg = (dst >> 8) & 0xFFu;
                dr = (dst >> 16) & 0xFFu;
            }
            else
            {
                dr = dst & 0xFFu;
                dg = (dst >> 8) & 0xFFu;
                db = (dst >> 16) & 0xFFu;
            }

            const u8 outR = static_cast<u8>((sr * a + dr * invA) >> 8);
            const u8 outG = static_cast<u8>((sg * a + dg * invA) >> 8);
            const u8 outB = static_cast<u8>((sb * a + db * invA) >> 8);

            dst = pack_color(outR, outG, outB, 255, fmt);
        }

        clip_bounds compute_clip(const software_render_target& target, const draw_clip_data& clip) noexcept
        {
            clip_bounds b{0, 0, static_cast<i32>(target.width), static_cast<i32>(target.height)};

            if (clip.enabled)
            {
                b.minX = max(b.minX, static_cast<i32>(std::floor(clip.bounds.x)));
                b.minY = max(b.minY, static_cast<i32>(std::floor(clip.bounds.y)));
                b.maxX = min(b.maxX, static_cast<i32>(std::ceil(clip.bounds.x + clip.bounds.width)));
                b.maxY = min(b.maxY, static_cast<i32>(std::ceil(clip.bounds.y + clip.bounds.height)));
            }

            return b;
        }

        const texture* find_texture(span<const texture> textures, h32<texture> id) noexcept
        {
            for (const auto& t : textures)
            {
                if (t.id == id)
                {
                    return &t;
                }
            }

            return nullptr;
        }

        f32 rounded_box_sdf(vec2 p, vec2 halfSize, f32 r) noexcept
        {
            const f32 qx = std::fabs(p.x) - halfSize.x + r;
            const f32 qy = std::fabs(p.y) - halfSize.y + r;
            const f32 mx = qx > 0.f ? qx : 0.f;
            const f32 my = qy > 0.f ? qy : 0.f;
            const f32 outside = std::sqrt(mx * mx + my * my);
            const f32 inside = min(max(qx, qy), 0.f);
            return outside + inside - r;
        }

        void rasterize_textured_rect(const software_render_target& target,
            const color& fill,
            const draw_textured_rect_data& data,
            const clip_bounds& clip,
            const texture& tex)
        {
            if (data.bounds.width <= 0.f || data.bounds.height <= 0.f || fill.a <= 0.001f || tex.width == 0 ||
                tex.height == 0 || tex.data.empty())
            {
                return;
            }

            const i32 x0 = max(clip.minX, static_cast<i32>(std::floor(data.bounds.x)));
            const i32 y0 = max(clip.minY, static_cast<i32>(std::floor(data.bounds.y)));
            const i32 x1 = min(clip.maxX, static_cast<i32>(std::ceil(data.bounds.x + data.bounds.width)));
            const i32 y1 = min(clip.maxY, static_cast<i32>(std::ceil(data.bounds.y + data.bounds.height)));

            if (x0 >= x1 || y0 >= y1)
            {
                return;
            }

            const u8 sr = float_to_u8(fill.r);
            const u8 sg = float_to_u8(fill.g);
            const u8 sb = float_to_u8(fill.b);

            const f32 invW = 1.f / data.bounds.width;
            const f32 invH = 1.f / data.bounds.height;
            const f32 texW = static_cast<f32>(tex.width);
            const f32 texH = static_cast<f32>(tex.height);

            for (i32 y = y0; y < y1; ++y)
            {
                const f32 vNorm = (static_cast<f32>(y) + 0.5f - data.bounds.y) * invH;

                if (vNorm < 0.f || vNorm >= 1.f)
                {
                    continue;
                }

                const f32 v = data.uvRect.y + vNorm * data.uvRect.w;
                const i32 ty = clamp_value(static_cast<i32>(v * texH), 0, static_cast<i32>(tex.height) - 1);
                const u8* const texRow = tex.data.data() + static_cast<usize>(ty) * tex.rowPitch;
                u32* const dstRow = target.pixels + static_cast<usize>(y) * target.stridePixels;

                const bool isRgba =
                    tex.format == texture_format::rgba8_unorm || tex.format == texture_format::rgba8_srgb;

                for (i32 x = x0; x < x1; ++x)
                {
                    const f32 uNorm = (static_cast<f32>(x) + 0.5f - data.bounds.x) * invW;

                    if (uNorm < 0.f || uNorm >= 1.f)
                    {
                        continue;
                    }

                    const f32 u = data.uvRect.x + uNorm * data.uvRect.z;
                    const i32 tx = clamp_value(static_cast<i32>(u * texW), 0, static_cast<i32>(tex.width) - 1);

                    if (isRgba)
                    {
                        const u8* const px = texRow + static_cast<usize>(tx) * 4u;
                        const f32 alpha = fill.a * (static_cast<f32>(px[3]) / 255.f);
                        if (alpha <= 0.f)
                        {
                            continue;
                        }
                        const u8 r = static_cast<u8>(sr * (static_cast<f32>(px[0]) / 255.f) + 0.5f);
                        const u8 g = static_cast<u8>(sg * (static_cast<f32>(px[1]) / 255.f) + 0.5f);
                        const u8 b = static_cast<u8>(sb * (static_cast<f32>(px[2]) / 255.f) + 0.5f);
                        blend_pixel(dstRow[x], r, g, b, alpha, target.format);
                    }
                    else
                    {
                        const u8 cov = texRow[tx];

                        if (cov == 0)
                        {
                            continue;
                        }

                        const f32 alpha = fill.a * (static_cast<f32>(cov) / 255.f);
                        blend_pixel(dstRow[x], sr, sg, sb, alpha, target.format);
                    }
                }
            }
        }

        void rasterize_rect(const software_render_target& target,
            const color& fill,
            const draw_rect_data& data,
            const clip_bounds& clip)
        {
            if (data.bounds.width <= 0.f || data.bounds.height <= 0.f)
            {
                return;
            }

            const bool hasFill = fill.a > 0.001f;
            const bool hasBorder = data.borderWidth > 0.001f && data.borderColor.a > 0.001f;

            if (!hasFill && !hasBorder)
            {
                return;
            }

            const i32 x0 = max(clip.minX, static_cast<i32>(std::floor(data.bounds.x)));
            const i32 y0 = max(clip.minY, static_cast<i32>(std::floor(data.bounds.y)));
            const i32 x1 = min(clip.maxX, static_cast<i32>(std::ceil(data.bounds.x + data.bounds.width)));
            const i32 y1 = min(clip.maxY, static_cast<i32>(std::ceil(data.bounds.y + data.bounds.height)));

            if (x0 >= x1 || y0 >= y1)
            {
                return;
            }

            const f32 maxR = min(data.bounds.width, data.bounds.height) * 0.5f;
            const vec4 cr{
                min(max(data.cornerRadius.x, 0.f), maxR),
                min(max(data.cornerRadius.y, 0.f), maxR),
                min(max(data.cornerRadius.z, 0.f), maxR),
                min(max(data.cornerRadius.w, 0.f), maxR),
            };

            const f32 largestR = max(max(cr.x, cr.y), max(cr.z, cr.w));

            const u8 fr = float_to_u8(fill.r);
            const u8 fg = float_to_u8(fill.g);
            const u8 fb = float_to_u8(fill.b);

            const u8 br = float_to_u8(data.borderColor.r);
            const u8 bg = float_to_u8(data.borderColor.g);
            const u8 bb = float_to_u8(data.borderColor.b);

            if (largestR <= 0.001f && !hasBorder && fill.a >= 0.999f)
            {
                const u32 packed = pack_color(fr, fg, fb, 255, target.format);

                for (i32 y = y0; y < y1; ++y)
                {
                    u32* const row = target.pixels + static_cast<usize>(y) * target.stridePixels;
                    oblo::fill(row + x0, row + x1, packed);
                }

                return;
            }

            const vec2 halfSize{data.bounds.width * 0.5f, data.bounds.height * 0.5f};
            const vec2 center{data.bounds.x + halfSize.x, data.bounds.y + halfSize.y};

            const f32 inset = max(largestR, data.borderWidth) + 1.5f;
            const i32 innerX0 = max(x0, static_cast<i32>(std::ceil(data.bounds.x + inset)));
            const i32 innerX1 = min(x1, static_cast<i32>(std::floor(data.bounds.x + data.bounds.width - inset)));
            const i32 innerY0 = max(y0, static_cast<i32>(std::ceil(data.bounds.y + inset)));
            const i32 innerY1 = min(y1, static_cast<i32>(std::floor(data.bounds.y + data.bounds.height - inset)));
            const bool canFastInterior = hasFill && innerX0 < innerX1 && innerY0 < innerY1;
            const u32 packedFill = pack_color(fr, fg, fb, 255, target.format);

            const auto shadePixel = [&](u32& dst, f32 px, f32 py)
            {
                const vec2 p{px - center.x, py - center.y};
                const f32 r = p.x >= 0.f ? (p.y < 0.f ? cr.y : cr.z) : (p.y < 0.f ? cr.x : cr.w);
                const f32 d = rounded_box_sdf(p, halfSize, r);

                if (d >= 0.75f)
                {
                    return;
                }

                const f32 outerCov = clamp_value(0.5f - d, 0.f, 1.f);

                if (hasFill)
                {
                    blend_pixel(dst, fr, fg, fb, fill.a * outerCov, target.format);
                }

                if (hasBorder)
                {
                    const f32 innerEdge = clamp_value(d + data.borderWidth + 0.5f, 0.f, 1.f);
                    const f32 borderCov = outerCov * innerEdge;

                    if (borderCov > 0.001f)
                    {
                        blend_pixel(dst, br, bg, bb, data.borderColor.a * borderCov, target.format);
                    }
                }
            };

            for (i32 y = y0; y < y1; ++y)
            {
                const f32 py = static_cast<f32>(y) + 0.5f;
                u32* const row = target.pixels + static_cast<usize>(y) * target.stridePixels;

                if (canFastInterior && y >= innerY0 && y < innerY1)
                {
                    for (i32 x = x0; x < innerX0; ++x)
                    {
                        shadePixel(row[x], static_cast<f32>(x) + 0.5f, py);
                    }

                    if (fill.a >= 0.999f)
                    {
                        oblo::fill(row + innerX0, row + innerX1, packedFill);
                    }
                    else
                    {
                        for (i32 x = innerX0; x < innerX1; ++x)
                        {
                            blend_pixel(row[x], fr, fg, fb, fill.a, target.format);
                        }
                    }

                    for (i32 x = innerX1; x < x1; ++x)
                    {
                        shadePixel(row[x], static_cast<f32>(x) + 0.5f, py);
                    }
                }
                else
                {
                    for (i32 x = x0; x < x1; ++x)
                    {
                        shadePixel(row[x], static_cast<f32>(x) + 0.5f, py);
                    }
                }
            }
        }

        void rasterize_capsule(const software_render_target& target,
            vec2 a,
            vec2 b,
            f32 halfWidth,
            const color& c,
            const clip_bounds& clip)
        {
            if (c.a <= 0.001f || halfWidth <= 0.f)
            {
                return;
            }

            const f32 pad = halfWidth + 1.5f;
            const i32 x0 = max(clip.minX, static_cast<i32>(std::floor(min(a.x, b.x) - pad)));
            const i32 y0 = max(clip.minY, static_cast<i32>(std::floor(min(a.y, b.y) - pad)));
            const i32 x1 = min(clip.maxX, static_cast<i32>(std::ceil(max(a.x, b.x) + pad)));
            const i32 y1 = min(clip.maxY, static_cast<i32>(std::ceil(max(a.y, b.y) + pad)));

            if (x0 >= x1 || y0 >= y1)
            {
                return;
            }

            const vec2 ab{b.x - a.x, b.y - a.y};
            const f32 abLenSq = ab.x * ab.x + ab.y * ab.y;
            const f32 invAbLenSq = abLenSq > 1e-6f ? (1.f / abLenSq) : 0.f;

            const u8 sr = float_to_u8(c.r);
            const u8 sg = float_to_u8(c.g);
            const u8 sb = float_to_u8(c.b);

            for (i32 y = y0; y < y1; ++y)
            {
                const f32 py = static_cast<f32>(y) + 0.5f;
                const f32 pay = py - a.y;
                u32* const row = target.pixels + static_cast<usize>(y) * target.stridePixels;

                for (i32 x = x0; x < x1; ++x)
                {
                    const f32 px = static_cast<f32>(x) + 0.5f;
                    const f32 pax = px - a.x;

                    const f32 t = clamp_value((pax * ab.x + pay * ab.y) * invAbLenSq, 0.f, 1.f);
                    const f32 dx = pax - ab.x * t;
                    const f32 dy = pay - ab.y * t;
                    const f32 dist = std::sqrt(dx * dx + dy * dy) - halfWidth;

                    if (dist >= 0.75f)
                    {
                        continue;
                    }

                    const f32 cov = clamp_value(0.5f - dist, 0.f, 1.f);
                    blend_pixel(row[x], sr, sg, sb, c.a * cov, target.format);
                }
            }
        }

        vec2 eval_cubic_bezier(vec2 p0, vec2 p1, vec2 p2, vec2 p3, f32 t) noexcept
        {
            const f32 u = 1.f - t;
            const f32 uu = u * u;
            const f32 tt = t * t;
            const f32 w0 = uu * u;
            const f32 w1 = 3.f * uu * t;
            const f32 w2 = 3.f * u * tt;
            const f32 w3 = tt * t;

            return {
                w0 * p0.x + w1 * p1.x + w2 * p2.x + w3 * p3.x,
                w0 * p0.y + w1 * p1.y + w2 * p2.y + w3 * p3.y,
            };
        }

        void rasterize_cubic_bezier(const software_render_target& target,
            const color& fill,
            const draw_cubic_bezier_data& data,
            const clip_bounds& clip)
        {
            if (fill.a <= 0.001f || data.thickness <= 0.f)
            {
                return;
            }

            constexpr i32 segments = 24;
            const f32 halfWidth = data.thickness * 0.5f;

            vec2 prev = data.p0;

            for (i32 i = 1; i <= segments; ++i)
            {
                const f32 t = static_cast<f32>(i) / static_cast<f32>(segments);
                const vec2 curr = eval_cubic_bezier(data.p0, data.p1, data.p2, data.p3, t);
                rasterize_capsule(target, prev, curr, halfWidth, fill, clip);
                prev = curr;
            }
        }
    }

    void render_software(const software_render_target& target,
        color clearColor,
        span<const draw_command> commands,
        span<const texture> textures)
    {
        if (!target.pixels || target.width == 0 || target.height == 0 || target.stridePixels < target.width)
        {
            return;
        }

        const u32 clearPacked = pack_color(clearColor, target.format);

        for (u32 y = 0; y < target.height; ++y)
        {
            u32* const row = target.pixels + static_cast<usize>(y) * target.stridePixels;
            oblo::fill(row, row + target.width, clearPacked);
        }

        clip_bounds clip{0, 0, static_cast<i32>(target.width), static_cast<i32>(target.height)};

        for (const auto& cmd : commands)
        {
            if (cmd.kind == draw_command_kind::clip)
            {
                clip = compute_clip(target, cmd.clip);
                continue;
            }

            if (clip.empty())
            {
                continue;
            }

            switch (cmd.kind)
            {
            case draw_command_kind::rect:
            case draw_command_kind::gradient_rect_h:
            case draw_command_kind::gradient_rect_v:
                rasterize_rect(target, cmd.fill, cmd.rect, clip);
                break;

            case draw_command_kind::textured_rect:
                if (const texture* const tex = find_texture(textures, cmd.texturedRect.texture))
                {
                    rasterize_textured_rect(target, cmd.fill, cmd.texturedRect, clip, *tex);
                }
                break;

            case draw_command_kind::line:
                rasterize_capsule(target, cmd.line.p0, cmd.line.p1, cmd.line.thickness * 0.5f, cmd.fill, clip);
                break;

            case draw_command_kind::cubic_bezier:
                rasterize_cubic_bezier(target, cmd.fill, cmd.cubicBezier, clip);
                break;

            case draw_command_kind::triangle:
                break;

            case draw_command_kind::clip:
                break;
            }
        }
    }
}
