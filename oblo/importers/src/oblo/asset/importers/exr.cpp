#include <oblo/asset/importers/exr.hpp>

#include <oblo/asset/import/import_config.hpp>
#include <oblo/asset/import/import_context.hpp>
#include <oblo/asset/import/import_preview.hpp>
#include <oblo/asset/processing/texture_processing.hpp>
#include <oblo/core/buffered_array.hpp>
#include <oblo/core/dynamic_array.hpp>
#include <oblo/core/filesystem/filesystem.hpp>
#include <oblo/core/finally.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/core/string/string_view.hpp>
#include <oblo/core/unreachable.hpp>
#include <oblo/core/utility.hpp>
#include <oblo/log/log.hpp>
#include <oblo/math/power_of_two.hpp>
#include <oblo/properties/serialization/data_document.hpp>
#include <oblo/scene/resources/texture.hpp>
#include <oblo/scene/resources/texture_format.hpp>
#include <oblo/scene/resources/traits.hpp>
#include <oblo/thread/parallel_for.hpp>

#include <zlib.h>

#define TINYEXR_IMPLEMENTATION
#include <tinyexr.h>

#include <bit>
#include <cstring>

namespace oblo::importers
{
    namespace
    {
        constexpr u16 HalfOne = 0x3c00u;

        // IEEE 754 binary16 -> binary32
        f32 f16_to_f32(u16 h)
        {
            const u32 sign = u32(h & 0x8000u) << 16u;
            const u32 exp = (h >> 10u) & 0x1fu;
            const u32 mant = h & 0x03ffu;

            u32 bits;

            if (exp == 0u)
            {
                if (mant == 0u)
                {
                    bits = sign;
                }
                else
                {
                    // Subnormal
                    u32 m = mant;
                    i32 e = -14;

                    while ((m & 0x0400u) == 0u)
                    {
                        m <<= 1u;
                        --e;
                    }

                    m &= 0x03ffu;
                    bits = sign | (u32(e + 127) << 23u) | (m << 13u);
                }
            }
            else if (exp == 0x1fu)
            {
                // Inf / NaN
                bits = sign | 0x7f800000u | (mant << 13u);
            }
            else
            {
                bits = sign | ((exp + (127u - 15u)) << 23u) | (mant << 13u);
            }

            return std::bit_cast<f32>(bits);
        }

        // IEEE 754 binary32 -> binary16 (round-to-nearest-even)
        u16 f32_to_f16(f32 f)
        {
            const u32 bits = std::bit_cast<u32>(f);
            const u32 sign = (bits >> 16u) & 0x8000u;
            const u32 exp = (bits >> 23u) & 0xffu;
            const u32 mant = bits & 0x007fffffu;

            if (exp == 0xffu)
            {
                // Inf / NaN
                if (mant != 0u)
                {
                    return u16(sign | 0x7e00u);
                }

                return u16(sign | 0x7c00u);
            }

            const i32 unbiasedExp = i32(exp) - 127;

            if (unbiasedExp > 15)
            {
                // Overflow -> Inf
                return u16(sign | 0x7c00u);
            }

            if (unbiasedExp < -24)
            {
                // Too small -> 0
                return u16(sign);
            }

            if (unbiasedExp < -14)
            {
                // Subnormal
                const u32 fullMant = mant | 0x00800000u;
                const u32 shift = u32(-unbiasedExp - 14);
                const u32 halfMant = fullMant >> (shift + 13u);
                const u32 remainder = fullMant & ((1u << (shift + 13u)) - 1u);
                const u32 halfway = 1u << (shift + 12u);

                u32 rounded = halfMant;

                if (remainder > halfway || (remainder == halfway && (halfMant & 1u) != 0u))
                {
                    ++rounded;
                }

                return u16(sign | rounded);
            }

            const u32 halfExp = u32(unbiasedExp + 15) << 10u;
            const u32 halfMant = mant >> 13u;
            const u32 remainder = mant & 0x1fffu;

            u32 result = sign | halfExp | halfMant;

            if (remainder > 0x1000u || (remainder == 0x1000u && (halfMant & 1u) != 0u))
            {
                ++result;
            }

            return u16(result);
        }

        enum class exr_pixel_kind : u8
        {
            half,
            f32,
            u32,
        };

        int find_channel_index(const EXRHeader& header, string_view name)
        {
            for (int i = 0; i < header.num_channels; ++i)
            {
                if (string_view{header.channels[i].name} == name)
                {
                    return i;
                }
            }

            return -1;
        }

        void select_channels(const EXRHeader& header, buffered_array<int, 4>& outIndices)
        {
            const int r = find_channel_index(header, "R");
            const int g = find_channel_index(header, "G");
            const int b = find_channel_index(header, "B");
            const int a = find_channel_index(header, "A");
            const int y = find_channel_index(header, "Y");

            if (r >= 0 && g >= 0 && b >= 0)
            {
                outIndices.push_back(r);
                outIndices.push_back(g);
                outIndices.push_back(b);

                if (a >= 0)
                {
                    outIndices.push_back(a);
                }

                return;
            }

            if (r >= 0 && g >= 0)
            {
                outIndices.push_back(r);
                outIndices.push_back(g);
                return;
            }

            if (y >= 0)
            {
                outIndices.push_back(y);
                return;
            }

            if (r >= 0)
            {
                outIndices.push_back(r);
                return;
            }

            const int count = min(header.num_channels, 4);

            for (int i = 0; i < count; ++i)
            {
                outIndices.push_back(i);
            }
        }

        exr_pixel_kind choose_pixel_kind(const EXRHeader& header, span<const int> channelIndices)
        {
            bool allHalf = true;
            bool allUint = true;

            for (const int ch : channelIndices)
            {
                const int type = header.pixel_types[ch];
                allHalf = allHalf && (type == TINYEXR_PIXELTYPE_HALF);
                allUint = allUint && (type == TINYEXR_PIXELTYPE_UINT);
            }

            if (allHalf)
            {
                return exr_pixel_kind::half;
            }

            if (allUint)
            {
                return exr_pixel_kind::u32;
            }

            return exr_pixel_kind::f32;
        }

        texture_format choose_texture_format(u32 channels, exr_pixel_kind kind, bool padRgbToRgba)
        {
            const u32 effectiveChannels = (padRgbToRgba && channels == 3) ? 4u : channels;

            constexpr texture_format halfFormats[] = {
                texture_format::r16_sfloat,
                texture_format::r16g16_sfloat,
                texture_format::r16g16b16_sfloat,
                texture_format::r16g16b16a16_sfloat,
            };

            constexpr texture_format f32Formats[] = {
                texture_format::r32_sfloat,
                texture_format::r32g32_sfloat,
                texture_format::r32g32b32_sfloat,
                texture_format::r32g32b32a32_sfloat,
            };

            constexpr texture_format u32Formats[] = {
                texture_format::r32_uint,
                texture_format::r32g32_uint,
                texture_format::r32g32b32_uint,
                texture_format::r32g32b32a32_uint,
            };

            switch (kind)
            {
            case exr_pixel_kind::half:
                return halfFormats[effectiveChannels - 1];
            case exr_pixel_kind::f32:
                return f32Formats[effectiveChannels - 1];
            case exr_pixel_kind::u32:
                return u32Formats[effectiveChannels - 1];
            default:
                unreachable();
            }
        }

        usize pixel_element_size(exr_pixel_kind kind)
        {
            return kind == exr_pixel_kind::half ? sizeof(u16) : sizeof(f32);
        }

        f32 read_channel_as_f32(const unsigned char* src, usize pixelIndex, int srcPixelType)
        {
            switch (srcPixelType)
            {
            case TINYEXR_PIXELTYPE_HALF: {
                u16 h;
                std::memcpy(&h, src + pixelIndex * sizeof(u16), sizeof(u16));
                return f16_to_f32(h);
            }
            case TINYEXR_PIXELTYPE_FLOAT: {
                f32 f;
                std::memcpy(&f, src + pixelIndex * sizeof(f32), sizeof(f32));
                return f;
            }
            case TINYEXR_PIXELTYPE_UINT: {
                u32 v;
                std::memcpy(&v, src + pixelIndex * sizeof(u32), sizeof(u32));
                return f32(v);
            }
            default:
                return 0.f;
            }
        }

        void copy_channel_pixel(
            byte* dst, const unsigned char* src, usize srcPixelIndex, int srcPixelType, exr_pixel_kind dstKind)
        {
            switch (dstKind)
            {
            case exr_pixel_kind::half: {
                const u16 h = srcPixelType == TINYEXR_PIXELTYPE_HALF
                    ? *reinterpret_cast<const u16*>(src + srcPixelIndex * sizeof(u16))
                    : f32_to_f16(read_channel_as_f32(src, srcPixelIndex, srcPixelType));
                std::memcpy(dst, &h, sizeof(u16));
                break;
            }
            case exr_pixel_kind::f32: {
                const f32 f = read_channel_as_f32(src, srcPixelIndex, srcPixelType);
                std::memcpy(dst, &f, sizeof(f32));
                break;
            }
            case exr_pixel_kind::u32: {
                u32 v;
                std::memcpy(&v, src + srcPixelIndex * sizeof(u32), sizeof(u32));
                std::memcpy(dst, &v, sizeof(u32));
                break;
            }
            }
        }

        void write_alpha_one(byte* dst, exr_pixel_kind kind)
        {
            switch (kind)
            {
            case exr_pixel_kind::half:
                std::memcpy(dst, &HalfOne, sizeof(u16));
                break;
            case exr_pixel_kind::f32: {
                const f32 one = 1.f;
                std::memcpy(dst, &one, sizeof(f32));
                break;
            }
            case exr_pixel_kind::u32: {
                const u32 one = 1u;
                std::memcpy(dst, &one, sizeof(u32));
                break;
            }
            }
        }

        bool decode_base_level(const EXRHeader& header,
            const EXRImage& image,
            span<const int> channelIndices,
            exr_pixel_kind kind,
            u32 dstChannels,
            bool padAlpha,
            span<byte> outData)
        {
            const u32 width = u32(image.width);
            const u32 height = u32(image.height);
            const u32 srcChannels = u32(channelIndices.size());
            const usize elemSize = pixel_element_size(kind);
            const usize dstPixelStride = usize(dstChannels) * elemSize;

            if (header.tiled)
            {
                for (int t = 0; t < image.num_tiles; ++t)
                {
                    const EXRTile& tile = image.tiles[t];

                    if (tile.level_x != 0 || tile.level_y != 0)
                    {
                        continue;
                    }

                    const u32 offsetX = u32(tile.offset_x * header.tile_size_x);
                    const u32 offsetY = u32(tile.offset_y * header.tile_size_y);
                    const u32 tileW = u32(tile.width);
                    const u32 tileH = u32(tile.height);

                    for (u32 y = 0; y < tileH; ++y)
                    {
                        const u32 dstY = offsetY + y;

                        if (dstY >= height)
                        {
                            break;
                        }

                        for (u32 x = 0; x < tileW; ++x)
                        {
                            const u32 dstX = offsetX + x;

                            if (dstX >= width)
                            {
                                break;
                            }

                            const usize srcIdx = usize(y) * usize(header.tile_size_x) + usize(x);
                            byte* dstPixel = outData.data() + (usize(dstY) * width + dstX) * dstPixelStride;

                            for (u32 c = 0; c < srcChannels; ++c)
                            {
                                const int ch = channelIndices[c];
                                copy_channel_pixel(dstPixel + usize(c) * elemSize,
                                    tile.images[ch],
                                    srcIdx,
                                    header.pixel_types[ch],
                                    kind);
                            }

                            if (padAlpha)
                            {
                                write_alpha_one(dstPixel + usize(srcChannels) * elemSize, kind);
                            }
                        }
                    }
                }
            }
            else
            {
                parallel_for(
                    [&](const job_range& rows)
                    {
                        for (u32 y = rows.begin; y < rows.end; ++y)
                        {
                            for (u32 x = 0; x < width; ++x)
                            {
                                const usize pixelIdx = usize(y) * width + x;
                                byte* dstPixel = outData.data() + pixelIdx * dstPixelStride;

                                for (u32 c = 0; c < srcChannels; ++c)
                                {
                                    const int ch = channelIndices[c];
                                    copy_channel_pixel(dstPixel + usize(c) * elemSize,
                                        image.images[ch],
                                        pixelIdx,
                                        header.pixel_types[ch],
                                        kind);
                                }

                                if (padAlpha)
                                {
                                    write_alpha_one(dstPixel + usize(srcChannels) * elemSize, kind);
                                }
                            }
                        }
                    },
                    job_range{0, height},
                    64u);
            }

            return true;
        }

        void generate_mip_level(span<const byte> prevData,
            u32 prevWidth,
            u32 prevHeight,
            span<byte> currData,
            u32 currWidth,
            u32 currHeight,
            u32 channels,
            exr_pixel_kind kind)
        {
            const usize elemSize = pixel_element_size(kind);
            const usize pixelStride = usize(channels) * elemSize;

            parallel_for_2d(
                [&](job_range rows, job_range cols)
                {
                    for (u32 i = rows.begin; i < rows.end; ++i)
                    {
                        for (u32 j = cols.begin; j < cols.end; ++j)
                        {
                            const u32 srcY = 2u * i;
                            const u32 srcX = 2u * j;

                            f32 sumF[4]{};
                            u64 sumU[4]{};
                            u32 samples = 0u;

                            for (u32 dy = 0; dy < 2u; ++dy)
                            {
                                const u32 py = srcY + dy;

                                if (py >= prevHeight)
                                {
                                    continue;
                                }

                                for (u32 dx = 0; dx < 2u; ++dx)
                                {
                                    const u32 px = srcX + dx;

                                    if (px >= prevWidth)
                                    {
                                        continue;
                                    }

                                    const byte* srcPixel = prevData.data() + (usize(py) * prevWidth + px) * pixelStride;

                                    for (u32 c = 0; c < channels; ++c)
                                    {
                                        const byte* srcElem = srcPixel + usize(c) * elemSize;

                                        switch (kind)
                                        {
                                        case exr_pixel_kind::half: {
                                            u16 h;
                                            std::memcpy(&h, srcElem, sizeof(u16));
                                            sumF[c] += f16_to_f32(h);
                                            break;
                                        }
                                        case exr_pixel_kind::f32: {
                                            f32 f;
                                            std::memcpy(&f, srcElem, sizeof(f32));
                                            sumF[c] += f;
                                            break;
                                        }
                                        case exr_pixel_kind::u32: {
                                            u32 v;
                                            std::memcpy(&v, srcElem, sizeof(u32));
                                            sumU[c] += v;
                                            break;
                                        }
                                        }
                                    }

                                    ++samples;
                                }
                            }

                            byte* dstPixel = currData.data() + (usize(i) * currWidth + j) * pixelStride;

                            for (u32 c = 0; c < channels; ++c)
                            {
                                byte* dstElem = dstPixel + usize(c) * elemSize;

                                switch (kind)
                                {
                                case exr_pixel_kind::half: {
                                    const u16 h = f32_to_f16(sumF[c] / f32(samples));
                                    std::memcpy(dstElem, &h, sizeof(u16));
                                    break;
                                }
                                case exr_pixel_kind::f32: {
                                    const f32 f = sumF[c] / f32(samples);
                                    std::memcpy(dstElem, &f, sizeof(f32));
                                    break;
                                }
                                case exr_pixel_kind::u32: {
                                    const u32 v = u32(sumU[c] / samples);
                                    std::memcpy(dstElem, &v, sizeof(u32));
                                    break;
                                }
                                }
                            }
                        }
                    }
                },
                job_range{0, currHeight},
                job_range{0, currWidth},
                64u,
                64u);
        }
    }

    bool exr::init(const import_config& config, import_preview& preview)
    {
        m_source = config.sourceFile;
        auto& node = preview.nodes.emplace_back();
        node.name = filesystem::stem(config.sourceFile).as<string>();
        node.artifactType = resource_type<texture>;

        return true;
    }

    bool exr::import(import_context ctx)
    {
        const auto& modelNodeConfig = ctx.get_import_node_configs()[0];

        if (!modelNodeConfig.enabled)
        {
            return true;
        }

        EXRVersion exrVersion;

        if (ParseEXRVersionFromFile(&exrVersion, m_source.c_str()) != TINYEXR_SUCCESS)
        {
            log::error("Invalid EXR version: {}", m_source);
            return false;
        }

        if (exrVersion.multipart)
        {
            log::error("Multipart EXR files are not supported: {}", m_source);
            return false;
        }

        EXRHeader exrHeader;
        InitEXRHeader(&exrHeader);

        const auto headerCleanup = finally([&exrHeader] { FreeEXRHeader(&exrHeader); });

        const char* err = nullptr;

        if (ParseEXRHeaderFromFile(&exrHeader, &exrVersion, m_source.c_str(), &err) != TINYEXR_SUCCESS)
        {
            log::error("Failed to parse EXR header {}: {}", m_source, err ? err : "unknown error");
            FreeEXRErrorMessage(err);
            return false;
        }

        if (exrHeader.num_channels <= 0)
        {
            log::error("EXR has no channels: {}", m_source);
            return false;
        }

        buffered_array<int, 4> channelIndices;
        select_channels(exrHeader, channelIndices);

        const auto& settings = ctx.get_settings();

        if (const auto swizzle = settings.find_child(settings.get_root(), "swizzle");
            swizzle != data_node::Invalid && settings.is_array(swizzle))
        {
            const auto swizzleCount = settings.children_count(swizzle);

            if (swizzleCount == 0 || swizzleCount > 4)
            {
                return false;
            }

            buffered_array<int, 4> swizzledIndices;
            u32 previousElement = data_node::Invalid;

            for (u32 i = 0; i < swizzleCount; ++i)
            {
                previousElement = settings.child_next(swizzle, previousElement);
                const auto c = settings.read_u32(previousElement);

                if (!c || *c >= channelIndices.size32())
                {
                    return false;
                }

                swizzledIndices.push_back(channelIndices[*c]);
            }

            channelIndices = std::move(swizzledIndices);
        }

        const exr_pixel_kind pixelKind = choose_pixel_kind(exrHeader, channelIndices);

        // Request source pixel type for selected channels so tinyexr doesn't silently convert HALF->FLOAT
        for (int i = 0; i < exrHeader.num_channels; ++i)
        {
            exrHeader.requested_pixel_types[i] = exrHeader.pixel_types[i];
        }

        EXRImage exrImage;
        InitEXRImage(&exrImage);

        const auto imageCleanup = finally([&exrImage] { FreeEXRImage(&exrImage); });

        if (LoadEXRImageFromFile(&exrImage, &exrHeader, m_source.c_str(), &err) != TINYEXR_SUCCESS)
        {
            log::error("Failed to load EXR image {}: {}", m_source, err ? err : "unknown error");
            FreeEXRErrorMessage(err);
            return false;
        }

        if (exrImage.width <= 0 || exrImage.height <= 0)
        {
            log::error("Invalid EXR dimensions {}x{}: {}", exrImage.width, exrImage.height, m_source);
            return false;
        }

        const u32 width = u32(exrImage.width);
        const u32 height = u32(exrImage.height);
        const u32 numLevels = max(1u, log2_round_down_power_of_two(min(width, height)));
        const u32 srcChannels = channelIndices.size32();
        const bool padRgbToRgba = srcChannels == 3u;
        const u32 dstChannels = padRgbToRgba ? 4u : srcChannels;
        const texture_format vkFormat = choose_texture_format(srcChannels, pixelKind, padRgbToRgba);

        texture out;

        if (!out.allocate({
                .vkFormat = vkFormat,
                .width = width,
                .height = height,
                .depth = 1,
                .dimensions = 2,
                .numLevels = numLevels,
                .numLayers = 1,
                .numFaces = 1,
                .isArray = false,
            }))
        {
            log::error("Failed to allocate texture for EXR: {}", m_source);
            return false;
        }

        if (!decode_base_level(exrHeader,
                exrImage,
                channelIndices,
                pixelKind,
                dstChannels,
                padRgbToRgba,
                out.get_data(0, 0, 0)))
        {
            return false;
        }

        for (u32 mipLevel = 1; mipLevel < numLevels; ++mipLevel)
        {
            const u32 prevWidth = width >> (mipLevel - 1u);
            const u32 prevHeight = height >> (mipLevel - 1u);
            const u32 currWidth = width >> mipLevel;
            const u32 currHeight = height >> mipLevel;

            generate_mip_level(out.get_data(mipLevel - 1u, 0, 0),
                prevWidth,
                prevHeight,
                out.get_data(mipLevel, 0, 0),
                currWidth,
                currHeight,
                dstChannels,
                pixelKind);
        }

        const texture_processing_options processingOptions =
            parse_texture_processing_options(settings, ctx.get_target());

        if (!process_texture(out, processingOptions))
        {
            return false;
        }

        string_builder outPath;

        if (!out.save(ctx.get_output_path(modelNodeConfig.id, outPath, ".ktx")))
        {
            return false;
        }

        m_result.id = modelNodeConfig.id;
        m_result.type = resource_traits<texture>::uuid;
        m_result.name = ctx.get_import_nodes()[0].name;
        m_result.path = outPath.as<string>();

        return true;
    }

    file_import_results exr::get_results()
    {
        const auto count = u32(!m_result.id.is_nil());

        return {
            .artifacts = {&m_result, count},
            .sourceFiles = {&m_source, count},
        };
    }
}
