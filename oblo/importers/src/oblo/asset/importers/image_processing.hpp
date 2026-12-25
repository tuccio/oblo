#pragma once

#include <oblo/core/debug.hpp>
#include <oblo/core/dynamic_array.hpp>
#include <oblo/core/span.hpp>
#include <oblo/core/types.hpp>
#include <oblo/core/utility.hpp>
#include <oblo/math/color.hpp>
#include <oblo/thread/parallel_for.hpp>

#include <type_traits>

namespace oblo::importers::image_processing
{
    enum class component
    {
        red,
        green,
        blue,
        alpha
    };

    template <component... Components>
    struct component_swizzle
    {
        static constexpr u32 count()
        {
            return sizeof...(Components);
        }

        template <component... OtherComponents, typename F, typename P>
        static constexpr void for_each(F&& f, const P& pixel)
        {
            (apply<find<OtherComponents>()>(f, pixel), ...);
        }

        template <u32 Index, typename F, typename P>
        static constexpr void apply([[maybe_unused]] F&& f, [[maybe_unused]] const P& pixel)
        {
            if constexpr (Index != ~u32{})
            {
                f(pixel[Index], Index);
            }
        }

        template <component Target>
        static constexpr u32 find()
        {
            constexpr component components[] = {Components...};

            for (u32 i = 0; i < count(); ++i)
            {
                if (components[i] == Target)
                {
                    return i;
                }
            }

            return ~u32{};
        }
    };

    namespace swizzle
    {
        using r = component_swizzle<component::red>;
        using rg = component_swizzle<component::red, component::green>;
        using rgb = component_swizzle<component::red, component::green, component::blue>;
        using rgba = component_swizzle<component::red, component::green, component::blue, component::alpha>;
    }

    template <typename T, usize Components>
    struct fixed_pixel_view
    {
        T* first;

        T& operator[](usize index) const noexcept
        {
            OBLO_ASSERT(index < Components);
            return first[index];
        }

        static fixed_pixel_view<T, Components> from(span<T> s)
        {
            OBLO_ASSERT(s.size() >= Components);
            return {s.data()};
        }
    };

    template <typename T, typename Swizzle>
    class image_view
    {
    public:
        static constexpr u32 Components = Swizzle::count();
        using byte_type = std::conditional_t<std::is_const_v<T>, const byte, byte>;
        using swizzle = Swizzle;
        using pixel_view = fixed_pixel_view<T, Components>;

        image_view() = default;
        image_view(const image_view&) = default;

        explicit image_view(span<byte_type> data, u32 width, u32 height, u32 rowPacking = Components) :
            m_width{width}, m_height{height}
        {
            OBLO_ASSERT(data.size() % (sizeof(T) * Components) == 0);
            OBLO_ASSERT(uintptr(data.data()) % alignof(T) == 0);

            m_view = span{reinterpret_cast<T*>(data.data()), data.size() / sizeof(T)};

            m_rowPitch = round_up_multiple(width * Components, rowPacking);
            OBLO_ASSERT(data.size() >= height * m_rowPitch);
        }

        image_view& operator=(const image_view&) = default;

        pixel_view at(u32 row, u32 column) const
        {
            OBLO_ASSERT(row < m_height && column < m_width);

            const u32 offset = m_rowPitch * row + column * Components;
            return pixel_view::from(m_view.subspan(offset));
        }

        u32 get_width() const
        {
            return m_width;
        }

        u32 get_height() const
        {
            return m_height;
        }

    private:
        span<T> m_view;
        u32 m_width{};
        u32 m_height{};
        u32 m_rowPitch{};
    };

    template <typename T>
    using image_view_r = image_view<T, swizzle::r>;

    template <typename T>
    using image_view_rg = image_view<T, swizzle::rg>;

    template <typename T>
    using image_view_rgb = image_view<T, swizzle::rgb>;

    template <typename T>
    using image_view_rgba = image_view<T, swizzle::rgba>;

    template <typename T, typename Swizzle, typename F>
    void for_each_pixel(image_view<T, Swizzle> image, F&& f)
    {
        const u32 w = image.get_width();
        const u32 h = image.get_height();

        for (u32 i = 0; i < w; ++i)
        {
            for (u32 j = 0; j < h; ++j)
            {
                f(i, j, image.at(i, j));
            }
        }
    }

    template <typename T, typename Swizzle, typename F>
    void parallel_for_each_pixel(image_view<T, Swizzle> image, F&& f)
    {
        const u32 h = image.get_height();
        const u32 w = image.get_width();

        parallel_for_2d(
            [&image, &f](job_range rows, job_range cols)
            {
                for (u32 i = rows.begin; i < rows.end; ++i)
                {
                    for (u32 j = cols.begin; j < cols.end; ++j)
                    {
                        f(i, j, image.at(i, j));
                    }
                }
            },
            job_range{0, h},
            job_range{0, w},
            64,
            64);
    }

    template <typename ColorSpace, typename T, typename Swizzle>
    struct box_filter_2x2
    {
        box_filter_2x2(ColorSpace, image_view<const T, Swizzle> previous) : previousLevel{previous} {}

        image_view<const T, Swizzle> previousLevel;

        void operator()(u32 i, u32 j, image_view<T, Swizzle>::pixel_view out) const
        {
            const u32 mipRow = 2 * i;
            const u32 mipColumn = 2 * j;

            u32 samples{};

            f32 sum[Swizzle::count()]{};

            for (u32 ip = mipRow; ip < mipRow + 2; ++ip)
            {
                if (ip >= previousLevel.get_height())
                {
                    continue;
                }

                for (u32 jp = mipColumn; jp < mipColumn + 2; ++jp)
                {
                    if (jp >= previousLevel.get_width())
                    {
                        continue;
                    }

                    ++samples;

                    const auto source = previousLevel.at(ip, jp);

                    Swizzle::template for_each<component::red, component::green, component::blue>(
                        [&sum](const T& c, u32 index)
                        {
                            const f32 f = color_convert_linear_f32(ColorSpace{}, c);
                            sum[index] += f;
                        },
                        source);

                    Swizzle::template for_each<component::alpha>(
                        [&sum](const T& c, u32 index)
                        {
                            // We assume alpha is always linear
                            const f32 f = color_convert_linear_f32(linear_color_tag{}, c);
                            sum[index] += f;
                        },
                        source);
                }
            }

            Swizzle::template for_each<component::red, component::green, component::blue>(
                [&sum, samples](T& c, u32 index)
                {
                    const f32 avg = sum[index] / f32(samples);
                    c = color_convert<T>(linear_color_tag{}, ColorSpace{}, avg);
                },
                out);

            Swizzle::template for_each<component::alpha>(
                [&sum, samples](T& c, u32 index)
                {
                    const f32 avg = sum[index] / f32(samples);
                    c = color_convert<T>(linear_color_tag{}, linear_color_tag{}, avg);
                },
                out);
        }
    };

    template <typename ColorSpace, typename T, typename Swizzle>
    box_filter_2x2(ColorSpace, image_view<const T, Swizzle>) -> box_filter_2x2<ColorSpace, T, Swizzle>;

    template <typename ColorSpace, typename T>
    struct alpha_weighted_box_filter_2x2
    {
        alpha_weighted_box_filter_2x2(ColorSpace, image_view<const T, swizzle::rgba> previous) :
            previousLevel{previous}
        {
        }

        image_view<const T, swizzle::rgba> previousLevel;

        void operator()(u32 i, u32 j, image_view<T, swizzle::rgba>::pixel_view out) const
        {
            const u32 mipRow = 2 * i;
            const u32 mipColumn = 2 * j;

            u32 samples{};
            f32 weightedRgb[3]{};
            f32 unweightedRgb[3]{};
            f32 sumAlpha{};

            for (u32 ip = mipRow; ip < mipRow + 2; ++ip)
            {
                if (ip >= previousLevel.get_height())
                {
                    continue;
                }

                for (u32 jp = mipColumn; jp < mipColumn + 2; ++jp)
                {
                    if (jp >= previousLevel.get_width())
                    {
                        continue;
                    }

                    ++samples;

                    const auto source = previousLevel.at(ip, jp);
                    const f32 alpha = color_convert_linear_f32(linear_color_tag{}, source[3]);
                    sumAlpha += alpha;

                    for (u32 c = 0; c < 3; ++c)
                    {
                        const f32 f = color_convert_linear_f32(ColorSpace{}, source[c]);
                        unweightedRgb[c] += f;
                        weightedRgb[c] += f * alpha;
                    }
                }
            }

            if (samples == 0)
            {
                return;
            }

            const bool hasAlpha = sumAlpha > 0.f;

            for (u32 c = 0; c < 3; ++c)
            {
                const f32 avg = hasAlpha ? (weightedRgb[c] / sumAlpha) : (unweightedRgb[c] / f32(samples));
                out[c] = color_convert<T>(linear_color_tag{}, ColorSpace{}, avg);
            }

            out[3] = color_convert<T>(linear_color_tag{}, linear_color_tag{}, sumAlpha / f32(samples));
        }
    };

    template <typename ColorSpace, typename T>
    alpha_weighted_box_filter_2x2(ColorSpace, image_view<const T, swizzle::rgba>)
        -> alpha_weighted_box_filter_2x2<ColorSpace, T>;

    inline f32 compute_alpha_coverage(image_view<const u8, swizzle::rgba> image, f32 alphaCutoff, f32 alphaScale = 1.f)
    {
        const u32 h = image.get_height();
        const u32 w = image.get_width();
        const u32 total = w * h;

        if (total == 0)
        {
            return 0.f;
        }

        u32 passing{};

        for (u32 i = 0; i < h; ++i)
        {
            for (u32 j = 0; j < w; ++j)
            {
                const f32 alpha = (f32(image.at(i, j)[3]) / 255.f) * alphaScale;

                if (alpha >= alphaCutoff)
                {
                    ++passing;
                }
            }
        }

        return f32(passing) / f32(total);
    }

    inline void preserve_alpha_coverage(image_view<u8, swizzle::rgba> image, f32 targetCoverage, f32 alphaCutoff)
    {
        if (targetCoverage <= 0.f || targetCoverage >= 1.f || alphaCutoff <= 0.f)
        {
            return;
        }

        const image_view<const u8, swizzle::rgba> constView{
            {reinterpret_cast<const byte*>(&image.at(0, 0)[0]),
                usize(image.get_width()) * usize(image.get_height()) * 4u},
            image.get_width(),
            image.get_height(),
        };

        f32 minScale = 0.f;
        f32 maxScale = 4.f;
        f32 bestScale = 1.f;

        for (u32 iter = 0; iter < 12; ++iter)
        {
            const f32 midScale = 0.5f * (minScale + maxScale);
            const f32 coverage = compute_alpha_coverage(constView, alphaCutoff, midScale);

            if (coverage > targetCoverage)
            {
                maxScale = midScale;
            }
            else
            {
                minScale = midScale;
            }

            bestScale = midScale;
        }

        parallel_for_each_pixel(image,
            [bestScale](u32, u32, image_view_rgba<u8>::pixel_view pixel)
            {
                const f32 scaled = min(255.f, max(0.f, f32(pixel[3]) * bestScale + 0.5f));
                pixel[3] = u8(scaled);
            });
    }

    inline void dilate_alpha_mask_rgb(image_view<u8, swizzle::rgba> image, f32 alphaCutoff, u32 iterations = 4)
    {
        const u32 h = image.get_height();
        const u32 w = image.get_width();

        if (w == 0 || h == 0 || iterations == 0)
        {
            return;
        }

        const u8 threshold = u8(min(255.f, max(1.f, alphaCutoff * 255.f)));
        const usize pixelCount = usize(w) * usize(h);

        dynamic_array<u8> validMask;
        validMask.resize(pixelCount);

        dynamic_array<u8> nextValidMask;
        nextValidMask.resize(pixelCount);

        dynamic_array<u8> rgbBuffer;
        rgbBuffer.resize(pixelCount * 3u);

        for (u32 y = 0; y < h; ++y)
        {
            for (u32 x = 0; x < w; ++x)
            {
                const auto p = image.at(y, x);
                const usize idx = usize(y) * w + x;
                validMask[idx] = p[3] >= threshold ? u8{1} : u8{0};
                rgbBuffer[idx * 3u + 0u] = p[0];
                rgbBuffer[idx * 3u + 1u] = p[1];
                rgbBuffer[idx * 3u + 2u] = p[2];
            }
        }

        for (u32 iter = 0; iter < iterations; ++iter)
        {
            bool anyFilled = false;
            nextValidMask.assign(validMask.begin(), validMask.end());

            for (u32 y = 0; y < h; ++y)
            {
                for (u32 x = 0; x < w; ++x)
                {
                    const usize idx = usize(y) * w + x;

                    if (validMask[idx])
                    {
                        continue;
                    }

                    u32 sumR{};
                    u32 sumG{};
                    u32 sumB{};
                    u32 count{};

                    for (i32 dy = -1; dy <= 1; ++dy)
                    {
                        const i32 ny = i32(y) + dy;

                        if (ny < 0 || ny >= i32(h))
                        {
                            continue;
                        }

                        for (i32 dx = -1; dx <= 1; ++dx)
                        {
                            const i32 nx = i32(x) + dx;

                            if (nx < 0 || nx >= i32(w))
                            {
                                continue;
                            }

                            const usize nIdx = usize(ny) * w + usize(nx);

                            if (!validMask[nIdx])
                            {
                                continue;
                            }

                            sumR += rgbBuffer[nIdx * 3u + 0u];
                            sumG += rgbBuffer[nIdx * 3u + 1u];
                            sumB += rgbBuffer[nIdx * 3u + 2u];
                            ++count;
                        }
                    }

                    if (count > 0)
                    {
                        rgbBuffer[idx * 3u + 0u] = u8(sumR / count);
                        rgbBuffer[idx * 3u + 1u] = u8(sumG / count);
                        rgbBuffer[idx * 3u + 2u] = u8(sumB / count);
                        nextValidMask[idx] = 1;
                        anyFilled = true;
                    }
                }
            }

            std::swap(validMask, nextValidMask);

            if (!anyFilled)
            {
                break;
            }
        }

        for (u32 y = 0; y < h; ++y)
        {
            for (u32 x = 0; x < w; ++x)
            {
                auto p = image.at(y, x);
                const usize idx = usize(y) * w + x;

                if (p[3] < threshold && validMask[idx])
                {
                    p[0] = rgbBuffer[idx * 3u + 0u];
                    p[1] = rgbBuffer[idx * 3u + 1u];
                    p[2] = rgbBuffer[idx * 3u + 2u];
                }
            }
        }
    }

    inline bool is_cutout_opacity_map(const u8* pixels, u32 width, u32 height, u32 channels)
    {
        if (!pixels || width == 0 || height == 0 || channels == 0)
        {
            return false;
        }

        const usize total = usize(width) * usize(height);
        usize transparentCount{};
        usize translucentCount{};
        usize opaqueCount{};

        for (usize i = 0; i < total; ++i)
        {
            const u8 a = pixels[i * channels];

            if (a < 38)
            {
                ++transparentCount;
            }
            else if (a > 217)
            {
                ++opaqueCount;
            }
            else
            {
                ++translucentCount;
            }
        }

        // Require actual cutout holes and mostly binary (0/1) values rather than translucent glass.
        return transparentCount > 0 && opaqueCount > 0 && (translucentCount * 5u < total);
    }
}