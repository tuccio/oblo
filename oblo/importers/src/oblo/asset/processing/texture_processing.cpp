#include <oblo/asset/processing/texture_processing.hpp>

#include <oblo/core/debug.hpp>
#include <oblo/core/utility.hpp>
#include <oblo/log/log.hpp>
#include <oblo/properties/property_value_wrapper.hpp>
#include <oblo/properties/serialization/data_document.hpp>
#include <oblo/scene/resources/texture.hpp>
#include <oblo/scene/resources/texture_format.hpp>
#include <oblo/thread/parallel_for.hpp>

#include <bc7enc.h>
#include <bcdec.h>
#include <rgbcx.h>

#include <bit>
#include <cstring>
#include <mutex>

namespace oblo::importers
{
    namespace
    {
        void ensure_encoders_initialized()
        {
            static std::once_flag initFlag;
            std::call_once(initFlag,
                []
                {
                    rgbcx::init();
                    bc7enc_compress_block_init();
                });
        }

        bool is_bcn_format(texture_format format)
        {
            switch (format)
            {
            case texture_format::bc1_rgb_unorm_block:
            case texture_format::bc1_rgb_srgb_block:
            case texture_format::bc1_rgba_unorm_block:
            case texture_format::bc1_rgba_srgb_block:
            case texture_format::bc2_unorm_block:
            case texture_format::bc2_srgb_block:
            case texture_format::bc3_unorm_block:
            case texture_format::bc3_srgb_block:
            case texture_format::bc4_unorm_block:
            case texture_format::bc4_snorm_block:
            case texture_format::bc5_unorm_block:
            case texture_format::bc5_snorm_block:
            case texture_format::bc6h_ufloat_block:
            case texture_format::bc6h_sfloat_block:
            case texture_format::bc7_unorm_block:
            case texture_format::bc7_srgb_block:
                return true;
            default:
                return false;
            }
        }

        u32 get_uncompressed_channels(texture_format format)
        {
            switch (format)
            {
            case texture_format::r8_unorm:
                return 1;
            case texture_format::r8g8_unorm:
                return 2;
            case texture_format::r8g8b8_unorm:
                return 3;
            case texture_format::r8g8b8a8_unorm:
            case texture_format::r8g8b8a8_srgb:
                return 4;
            default:
                return 0;
            }
        }

        bool encode_to_bc4(texture& tex)
        {
            const texture_desc srcDesc = tex.get_description();

            if (srcDesc.vkFormat != texture_format::r8_unorm || srcDesc.dimensions != 2)
            {
                return false;
            }

            ensure_encoders_initialized();

            texture_desc dstDesc = srcDesc;
            dstDesc.vkFormat = texture_format::bc4_unorm_block;

            texture dst;

            if (!dst.allocate(dstDesc))
            {
                return false;
            }

            for (u32 level = 0; level < srcDesc.numLevels; ++level)
            {
                const u32 mipWidth = max(1u, srcDesc.width >> level);
                const u32 mipHeight = max(1u, srcDesc.height >> level);
                const u32 blocksX = (mipWidth + 3u) / 4u;
                const u32 blocksY = (mipHeight + 3u) / 4u;
                const u32 srcRowPitch = tex.get_row_pitch(level);

                for (u32 layer = 0; layer < srcDesc.numLayers; ++layer)
                {
                    for (u32 face = 0; face < srcDesc.numFaces; ++face)
                    {
                        const span<const byte> srcData = tex.get_data(level, face, layer);
                        const span<byte> dstData = dst.get_data(level, face, layer);

                        const auto* srcBytes = reinterpret_cast<const u8*>(srcData.data());
                        auto* dstBytes = reinterpret_cast<u8*>(dstData.data());

                        parallel_for_2d(
                            [=](job_range blockRows, job_range blockCols)
                            {
                                u8 blockPixels[16];

                                for (u32 by = blockRows.begin; by < blockRows.end; ++by)
                                {
                                    for (u32 bx = blockCols.begin; bx < blockCols.end; ++bx)
                                    {
                                        for (u32 py = 0; py < 4u; ++py)
                                        {
                                            const u32 y = min(by * 4u + py, mipHeight - 1u);
                                            const u8* rowPtr = srcBytes + usize(y) * srcRowPitch;

                                            for (u32 px = 0; px < 4u; ++px)
                                            {
                                                const u32 x = min(bx * 4u + px, mipWidth - 1u);
                                                blockPixels[py * 4u + px] = rowPtr[x];
                                            }
                                        }

                                        u8* dstBlock = dstBytes + usize(by * blocksX + bx) * BCDEC_BC4_BLOCK_SIZE;
                                        rgbcx::encode_bc4(dstBlock, blockPixels, 1);
                                    }
                                }
                            },
                            job_range{0, blocksY},
                            job_range{0, blocksX},
                            16,
                            16);
                    }
                }
            }

            tex = std::move(dst);
            return true;
        }

        u16 float_to_half_unsigned(f32 f)
        {
            if (!(f > 0.f))
            {
                return 0;
            }

            if (f >= 65504.f)
            {
                return 0x7BFF;
            }

            const u32 bits = std::bit_cast<u32>(f);
            const i32 exp = i32((bits >> 23) & 0xFFu) - 127 + 15;
            const u32 mant = bits & 0x7FFFFFu;

            if (exp <= 0)
            {
                if (exp < -10)
                {
                    return 0;
                }

                const u32 m = (mant | 0x800000u) >> u32(1 - exp + 13);
                return u16(m);
            }

            if (exp >= 31)
            {
                return 0x7BFF;
            }

            return u16((u32(exp) << 10) | (mant >> 13));
        }

        u16 half_to_half_unsigned(u16 h)
        {
            if ((h & 0x8000u) != 0u)
            {
                return 0;
            }

            if ((h & 0x7C00u) == 0x7C00u)
            {
                return (h & 0x03FFu) != 0u ? u16{0} : u16{0x7BFF};
            }

            return h;
        }

        u32 quantize_bc6h_10bit_uf16(u16 halfVal)
        {
            const u32 unquant = min(0xFFFFu, (u32(halfVal) * 64u + 15u) / 31u);
            return min(1023u, (unquant + 32u) >> 6);
        }

        u32 unquantize_bc6h_10bit_uf16(u32 q)
        {
            if (q == 0)
            {
                return 0;
            }

            if (q >= 1023)
            {
                return 0xFFFF;
            }

            return (q << 6) + 32u;
        }

        void encode_bc6h_block_mode11(u8* dstBlock, const u16 pixels[16][3])
        {
            u16 minC[3] = {0x7BFF, 0x7BFF, 0x7BFF};
            u16 maxC[3] = {0, 0, 0};

            for (u32 i = 0; i < 16; ++i)
            {
                for (u32 c = 0; c < 3; ++c)
                {
                    minC[c] = min(minC[c], pixels[i][c]);
                    maxC[c] = max(maxC[c], pixels[i][c]);
                }
            }

            u32 ep0[3] = {
                quantize_bc6h_10bit_uf16(minC[0]),
                quantize_bc6h_10bit_uf16(minC[1]),
                quantize_bc6h_10bit_uf16(minC[2]),
            };
            u32 ep1[3] = {
                quantize_bc6h_10bit_uf16(maxC[0]),
                quantize_bc6h_10bit_uf16(maxC[1]),
                quantize_bc6h_10bit_uf16(maxC[2]),
            };

            constexpr u32 weights4[16] = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};

            u32 uq0[3] = {
                unquantize_bc6h_10bit_uf16(ep0[0]),
                unquantize_bc6h_10bit_uf16(ep0[1]),
                unquantize_bc6h_10bit_uf16(ep0[2]),
            };
            u32 uq1[3] = {
                unquantize_bc6h_10bit_uf16(ep1[0]),
                unquantize_bc6h_10bit_uf16(ep1[1]),
                unquantize_bc6h_10bit_uf16(ep1[2]),
            };

            i32 palette[16][3];
            for (u32 w = 0; w < 16; ++w)
            {
                for (u32 c = 0; c < 3; ++c)
                {
                    const u32 interp = (uq0[c] * (64u - weights4[w]) + uq1[c] * weights4[w] + 32u) >> 6;
                    palette[w][c] = i32((interp * 31u) >> 6);
                }
            }

            u8 indices[16];
            for (u32 i = 0; i < 16; ++i)
            {
                u64 bestErr = ~u64{};
                u8 bestIdx = 0;

                for (u32 w = 0; w < 16; ++w)
                {
                    const i64 dr = i64(pixels[i][0]) - i64(palette[w][0]);
                    const i64 dg = i64(pixels[i][1]) - i64(palette[w][1]);
                    const i64 db = i64(pixels[i][2]) - i64(palette[w][2]);
                    const u64 err = u64(dr * dr + dg * dg + db * db);

                    if (err < bestErr)
                    {
                        bestErr = err;
                        bestIdx = u8(w);
                    }
                }

                indices[i] = bestIdx;
            }

            if (indices[0] >= 8)
            {
                for (u32 c = 0; c < 3; ++c)
                {
                    const u32 tmp = ep0[c];
                    ep0[c] = ep1[c];
                    ep1[c] = tmp;
                }

                for (u32 i = 0; i < 16; ++i)
                {
                    indices[i] = u8(15u - indices[i]);
                }
            }

            u64 low = 0;
            u64 high = 0;
            u32 bitPos = 0;

            auto writeBits = [&low, &high, &bitPos](u64 val, u32 count)
            {
                if (bitPos < 64)
                {
                    low |= val << bitPos;
                    if (bitPos + count > 64)
                    {
                        high |= val >> (64 - bitPos);
                    }
                }
                else
                {
                    high |= val << (bitPos - 64);
                }

                bitPos += count;
            };

            writeBits(0b00011u, 5);
            writeBits(ep0[0], 10);
            writeBits(ep0[1], 10);
            writeBits(ep0[2], 10);
            writeBits(ep1[0], 10);
            writeBits(ep1[1], 10);
            writeBits(ep1[2], 10);
            writeBits(indices[0], 3);

            for (u32 i = 1; i < 16; ++i)
            {
                writeBits(indices[i], 4);
            }

            std::memcpy(dstBlock, &low, 8);
            std::memcpy(dstBlock + 8, &high, 8);
        }

        bool encode_to_bc6h(texture& tex)
        {
            const texture_desc srcDesc = tex.get_description();
            bool isHalf = false;
            u32 srcChannels = 0u;

            switch (srcDesc.vkFormat)
            {
            case texture_format::r16g16b16_sfloat:
                isHalf = true;
                srcChannels = 3u;
                break;
            case texture_format::r16g16b16a16_sfloat:
                isHalf = true;
                srcChannels = 4u;
                break;
            case texture_format::r32g32b32_sfloat:
                srcChannels = 3u;
                break;
            case texture_format::r32g32b32a32_sfloat:
                srcChannels = 4u;
                break;
            default:
                break;
            }

            if (srcChannels < 3 || srcDesc.dimensions != 2)
            {
                return false;
            }

            texture_desc dstDesc = srcDesc;
            dstDesc.vkFormat = texture_format::bc6h_ufloat_block;

            texture dst;

            if (!dst.allocate(dstDesc))
            {
                return false;
            }

            for (u32 level = 0; level < srcDesc.numLevels; ++level)
            {
                const u32 mipWidth = max(1u, srcDesc.width >> level);
                const u32 mipHeight = max(1u, srcDesc.height >> level);
                const u32 blocksX = (mipWidth + 3u) / 4u;
                const u32 blocksY = (mipHeight + 3u) / 4u;
                const u32 srcRowPitch = tex.get_row_pitch(level);

                for (u32 layer = 0; layer < srcDesc.numLayers; ++layer)
                {
                    for (u32 face = 0; face < srcDesc.numFaces; ++face)
                    {
                        const span<const byte> srcData = tex.get_data(level, face, layer);
                        const span<byte> dstData = dst.get_data(level, face, layer);

                        const auto* srcBytes = reinterpret_cast<const u8*>(srcData.data());
                        auto* dstBytes = reinterpret_cast<u8*>(dstData.data());

                        parallel_for_2d(
                            [=](job_range blockRows, job_range blockCols)
                            {
                                u16 blockPixels[16][3];

                                for (u32 by = blockRows.begin; by < blockRows.end; ++by)
                                {
                                    for (u32 bx = blockCols.begin; bx < blockCols.end; ++bx)
                                    {
                                        for (u32 py = 0; py < 4u; ++py)
                                        {
                                            const u32 y = min(by * 4u + py, mipHeight - 1u);
                                            const u8* rowBytes = srcBytes + usize(y) * srcRowPitch;

                                            for (u32 px = 0; px < 4u; ++px)
                                            {
                                                const u32 x = min(bx * 4u + px, mipWidth - 1u);
                                                const u32 dstIdx = py * 4u + px;

                                                if (isHalf)
                                                {
                                                    const auto* pixel =
                                                        reinterpret_cast<const u16*>(rowBytes) + usize(x) * srcChannels;
                                                    blockPixels[dstIdx][0] = half_to_half_unsigned(pixel[0]);
                                                    blockPixels[dstIdx][1] = half_to_half_unsigned(pixel[1]);
                                                    blockPixels[dstIdx][2] = half_to_half_unsigned(pixel[2]);
                                                }
                                                else
                                                {
                                                    const auto* pixel =
                                                        reinterpret_cast<const f32*>(rowBytes) + usize(x) * srcChannels;
                                                    blockPixels[dstIdx][0] = float_to_half_unsigned(pixel[0]);
                                                    blockPixels[dstIdx][1] = float_to_half_unsigned(pixel[1]);
                                                    blockPixels[dstIdx][2] = float_to_half_unsigned(pixel[2]);
                                                }
                                            }
                                        }

                                        u8* dstBlock = dstBytes + usize(by * blocksX + bx) * BCDEC_BC6H_BLOCK_SIZE;
                                        encode_bc6h_block_mode11(dstBlock, blockPixels);
                                    }
                                }
                            },
                            job_range{0, blocksY},
                            job_range{0, blocksX},
                            16,
                            16);
                    }
                }
            }

            tex = std::move(dst);
            return true;
        }

        bool encode_to_bc7(texture& tex, bool isSrgb)
        {
            const texture_desc srcDesc = tex.get_description();
            const u32 srcChannels = get_uncompressed_channels(srcDesc.vkFormat);

            if (srcChannels < 3 || srcDesc.dimensions != 2)
            {
                return false;
            }

            ensure_encoders_initialized();

            texture_desc dstDesc = srcDesc;
            dstDesc.vkFormat = isSrgb ? texture_format::bc7_srgb_block : texture_format::bc7_unorm_block;

            texture dst;

            if (!dst.allocate(dstDesc))
            {
                return false;
            }

            bc7enc_compress_block_params params;
            bc7enc_compress_block_params_init(&params);
            params.m_uber_level = 0;
            params.m_max_partitions = 16;

            if (!isSrgb)
            {
                bc7enc_compress_block_params_init_linear_weights(&params);
            }

            for (u32 level = 0; level < srcDesc.numLevels; ++level)
            {
                const u32 mipWidth = max(1u, srcDesc.width >> level);
                const u32 mipHeight = max(1u, srcDesc.height >> level);
                const u32 blocksX = (mipWidth + 3u) / 4u;
                const u32 blocksY = (mipHeight + 3u) / 4u;
                const u32 srcRowPitch = tex.get_row_pitch(level);

                for (u32 layer = 0; layer < srcDesc.numLayers; ++layer)
                {
                    for (u32 face = 0; face < srcDesc.numFaces; ++face)
                    {
                        const span<const byte> srcData = tex.get_data(level, face, layer);
                        const span<byte> dstData = dst.get_data(level, face, layer);

                        const auto* srcBytes = reinterpret_cast<const u8*>(srcData.data());
                        auto* dstBytes = reinterpret_cast<u8*>(dstData.data());

                        parallel_for_2d(
                            [=](job_range blockRows, job_range blockCols)
                            {
                                u8 blockPixels[16 * 4];

                                for (u32 by = blockRows.begin; by < blockRows.end; ++by)
                                {
                                    for (u32 bx = blockCols.begin; bx < blockCols.end; ++bx)
                                    {
                                        for (u32 py = 0; py < 4u; ++py)
                                        {
                                            const u32 y = min(by * 4u + py, mipHeight - 1u);
                                            const u8* rowPtr = srcBytes + usize(y) * srcRowPitch;

                                            for (u32 px = 0; px < 4u; ++px)
                                            {
                                                const u32 x = min(bx * 4u + px, mipWidth - 1u);
                                                const u8* pixel = rowPtr + usize(x) * srcChannels;

                                                const u32 dstIdx = (py * 4u + px) * 4u;
                                                blockPixels[dstIdx + 0u] = pixel[0];
                                                blockPixels[dstIdx + 1u] = pixel[1];
                                                blockPixels[dstIdx + 2u] = pixel[2];
                                                blockPixels[dstIdx + 3u] = srcChannels == 4u ? pixel[3] : u8{255};
                                            }
                                        }

                                        u8* dstBlock = dstBytes + usize(by * blocksX + bx) * BCDEC_BC7_BLOCK_SIZE;
                                        bc7enc_compress_block(dstBlock, blockPixels, &params);
                                    }
                                }
                            },
                            job_range{0, blocksY},
                            job_range{0, blocksX},
                            16,
                            16);
                    }
                }
            }

            tex = std::move(dst);
            return true;
        }

        bool encode_to_bc5(texture& tex)
        {
            const texture_desc srcDesc = tex.get_description();
            const u32 srcChannels = get_uncompressed_channels(srcDesc.vkFormat);

            if (srcChannels < 2 || srcDesc.dimensions != 2)
            {
                return false;
            }

            ensure_encoders_initialized();

            texture_desc dstDesc = srcDesc;
            dstDesc.vkFormat = texture_format::bc5_unorm_block;

            texture dst;

            if (!dst.allocate(dstDesc))
            {
                return false;
            }

            for (u32 level = 0; level < srcDesc.numLevels; ++level)
            {
                const u32 mipWidth = max(1u, srcDesc.width >> level);
                const u32 mipHeight = max(1u, srcDesc.height >> level);
                const u32 blocksX = (mipWidth + 3u) / 4u;
                const u32 blocksY = (mipHeight + 3u) / 4u;
                const u32 srcRowPitch = tex.get_row_pitch(level);

                for (u32 layer = 0; layer < srcDesc.numLayers; ++layer)
                {
                    for (u32 face = 0; face < srcDesc.numFaces; ++face)
                    {
                        const span<const byte> srcData = tex.get_data(level, face, layer);
                        const span<byte> dstData = dst.get_data(level, face, layer);

                        const auto* srcBytes = reinterpret_cast<const u8*>(srcData.data());
                        auto* dstBytes = reinterpret_cast<u8*>(dstData.data());

                        parallel_for_2d(
                            [=](job_range blockRows, job_range blockCols)
                            {
                                u8 blockPixels[16 * 2];

                                for (u32 by = blockRows.begin; by < blockRows.end; ++by)
                                {
                                    for (u32 bx = blockCols.begin; bx < blockCols.end; ++bx)
                                    {
                                        for (u32 py = 0; py < 4u; ++py)
                                        {
                                            const u32 y = min(by * 4u + py, mipHeight - 1u);
                                            const u8* rowPtr = srcBytes + usize(y) * srcRowPitch;

                                            for (u32 px = 0; px < 4u; ++px)
                                            {
                                                const u32 x = min(bx * 4u + px, mipWidth - 1u);
                                                const u8* pixel = rowPtr + usize(x) * srcChannels;

                                                const u32 dstIdx = (py * 4u + px) * 2u;
                                                blockPixels[dstIdx + 0u] = pixel[0];
                                                blockPixels[dstIdx + 1u] = pixel[1];
                                            }
                                        }

                                        u8* dstBlock = dstBytes + usize(by * blocksX + bx) * BCDEC_BC5_BLOCK_SIZE;
                                        rgbcx::encode_bc5(dstBlock, blockPixels, 0, 1, 2);
                                    }
                                }
                            },
                            job_range{0, blocksY},
                            job_range{0, blocksX},
                            16,
                            16);
                    }
                }
            }

            tex = std::move(dst);
            return true;
        }

        bool decode_bc5_to_rg8(texture& tex)
        {
            const texture_desc srcDesc = tex.get_description();

            if (srcDesc.vkFormat != texture_format::bc5_unorm_block || srcDesc.dimensions != 2)
            {
                return false;
            }

            texture_desc dstDesc = srcDesc;
            dstDesc.vkFormat = texture_format::r8g8_unorm;

            texture dst;

            if (!dst.allocate(dstDesc))
            {
                return false;
            }

            for (u32 level = 0; level < srcDesc.numLevels; ++level)
            {
                const u32 mipWidth = max(1u, srcDesc.width >> level);
                const u32 mipHeight = max(1u, srcDesc.height >> level);
                const u32 blocksX = (mipWidth + 3u) / 4u;
                const u32 blocksY = (mipHeight + 3u) / 4u;
                const u32 dstRowPitch = dst.get_row_pitch(level);

                for (u32 layer = 0; layer < srcDesc.numLayers; ++layer)
                {
                    for (u32 face = 0; face < srcDesc.numFaces; ++face)
                    {
                        const span<const byte> srcData = tex.get_data(level, face, layer);
                        const span<byte> dstData = dst.get_data(level, face, layer);

                        const auto* srcBytes = reinterpret_cast<const u8*>(srcData.data());
                        auto* dstBytes = reinterpret_cast<u8*>(dstData.data());

                        parallel_for_2d(
                            [=](job_range blockRows, job_range blockCols)
                            {
                                u8 blockPixels[4 * 4 * 2];

                                for (u32 by = blockRows.begin; by < blockRows.end; ++by)
                                {
                                    for (u32 bx = blockCols.begin; bx < blockCols.end; ++bx)
                                    {
                                        const u8* srcBlock = srcBytes + usize(by * blocksX + bx) * BCDEC_BC5_BLOCK_SIZE;
                                        bcdec_bc5(srcBlock, blockPixels, 4 * 2);

                                        for (u32 py = 0; py < 4u; ++py)
                                        {
                                            const u32 y = by * 4u + py;

                                            if (y >= mipHeight)
                                            {
                                                break;
                                            }

                                            const u32 copyWidth = min(4u, mipWidth - bx * 4u);
                                            u8* dstRow = dstBytes + usize(y) * dstRowPitch + usize(bx * 4u) * 2u;
                                            std::memcpy(dstRow, blockPixels + usize(py) * 8u, usize(copyWidth) * 2u);
                                        }
                                    }
                                }
                            },
                            job_range{0, blocksY},
                            job_range{0, blocksX},
                            16,
                            16);
                    }
                }
            }

            tex = std::move(dst);
            return true;
        }

        bool strip_to_rg8(texture& tex)
        {
            const texture_desc srcDesc = tex.get_description();
            const u32 srcChannels = get_uncompressed_channels(srcDesc.vkFormat);

            if (srcChannels < 2 || srcDesc.dimensions != 2)
            {
                return false;
            }

            if (srcChannels == 2)
            {
                return true;
            }

            texture_desc dstDesc = srcDesc;
            dstDesc.vkFormat = texture_format::r8g8_unorm;

            texture dst;

            if (!dst.allocate(dstDesc))
            {
                return false;
            }

            for (u32 level = 0; level < srcDesc.numLevels; ++level)
            {
                const u32 mipWidth = max(1u, srcDesc.width >> level);
                const u32 mipHeight = max(1u, srcDesc.height >> level);
                const u32 srcRowPitch = tex.get_row_pitch(level);
                const u32 dstRowPitch = dst.get_row_pitch(level);

                for (u32 layer = 0; layer < srcDesc.numLayers; ++layer)
                {
                    for (u32 face = 0; face < srcDesc.numFaces; ++face)
                    {
                        const span<const byte> srcData = tex.get_data(level, face, layer);
                        const span<byte> dstData = dst.get_data(level, face, layer);

                        const auto* srcBytes = reinterpret_cast<const u8*>(srcData.data());
                        auto* dstBytes = reinterpret_cast<u8*>(dstData.data());

                        parallel_for_2d(
                            [=](job_range rows, job_range cols)
                            {
                                for (u32 y = rows.begin; y < rows.end; ++y)
                                {
                                    const u8* srcRow = srcBytes + usize(y) * srcRowPitch;
                                    u8* dstRow = dstBytes + usize(y) * dstRowPitch;

                                    for (u32 x = cols.begin; x < cols.end; ++x)
                                    {
                                        dstRow[usize(x) * 2u + 0u] = srcRow[usize(x) * srcChannels + 0u];
                                        dstRow[usize(x) * 2u + 1u] = srcRow[usize(x) * srcChannels + 1u];
                                    }
                                }
                            },
                            job_range{0, mipHeight},
                            job_range{0, mipWidth},
                            64,
                            64);
                    }
                }
            }

            tex = std::move(dst);
            return true;
        }
    }

    texture_usage parse_texture_usage(const data_document& settings)
    {
        if (!settings.is_initialized())
        {
            return texture_usage::generic;
        }

        if (const auto usageNode = settings.find_child(settings.get_root(), "usage"); usageNode != data_node::Invalid)
        {
            if (const auto usageStr = settings.read_string(usageNode))
            {
                if (usageStr->str() == "normal_map")
                {
                    return texture_usage::normal_map;
                }

                if (usageStr->str() == "alpha_mask")
                {
                    return texture_usage::alpha_mask;
                }
            }
        }

        return texture_usage::generic;
    }

    texture_processing_options parse_texture_processing_options(const data_document& settings, artifact_target target)
    {
        texture_processing_options options{
            .usage = parse_texture_usage(settings),
            .target = target,
        };

        if (settings.is_initialized())
        {
            if (const auto compressionNode = settings.find_child(settings.get_root(), "compression");
                compressionNode != data_node::Invalid)
            {
                if (const auto compressionStr = settings.read_string(compressionNode);
                    compressionStr && compressionStr->str() == "none")
                {
                    options.target.textureCompression = texture_compression_target::none;
                }
            }

            if (const auto cutoffNode = settings.find_child(settings.get_root(), "alphaCutoff");
                cutoffNode != data_node::Invalid)
            {
                options.alphaCutoff = settings.read_f32(cutoffNode).value_or(0.5f);
            }
        }

        return options;
    }

    void set_texture_usage(data_document& settings, texture_usage usage, f32 alphaCutoff)
    {
        if (usage == texture_usage::generic)
        {
            return;
        }

        if (settings.get_root() == data_node::Invalid)
        {
            settings.init();
        }

        if (usage == texture_usage::normal_map)
        {
            settings.child_value(settings.get_root(), "usage", property_value_wrapper{string_view{"normal_map"}});
        }
        else if (usage == texture_usage::alpha_mask)
        {
            settings.child_value(settings.get_root(), "usage", property_value_wrapper{string_view{"alpha_mask"}});
            settings.child_value(settings.get_root(), "alphaCutoff", property_value_wrapper{alphaCutoff});
        }
    }

    bool process_texture(texture& tex, const texture_processing_options& options)
    {
        const texture_desc desc = tex.get_description();

        if (options.usage == texture_usage::normal_map)
        {
            switch (options.target.textureCompression)
            {
            case texture_compression_target::bcn:
                if (desc.vkFormat == texture_format::bc5_unorm_block)
                {
                    return true;
                }

                return encode_to_bc5(tex);

            case texture_compression_target::none:
                if (desc.vkFormat == texture_format::bc5_unorm_block)
                {
                    return decode_bc5_to_rg8(tex);
                }

                return strip_to_rg8(tex);
            }

            return false;
        }

        switch (options.target.textureCompression)
        {
        case texture_compression_target::none:
            return true;

        case texture_compression_target::bcn:
            switch (desc.vkFormat)
            {
            case texture_format::r8_unorm:
                return encode_to_bc4(tex);

            case texture_format::r8g8_unorm:
                return encode_to_bc5(tex);

            case texture_format::r8g8b8_unorm:
            case texture_format::r8g8b8a8_unorm:
                return encode_to_bc7(tex, false);

            case texture_format::r8g8b8a8_srgb:
                return encode_to_bc7(tex, true);

            case texture_format::r16g16b16_sfloat:
            case texture_format::r16g16b16a16_sfloat:
            case texture_format::r32g32b32_sfloat:
            case texture_format::r32g32b32a32_sfloat:
                return encode_to_bc6h(tex);

            default:
                if (!is_bcn_format(desc.vkFormat))
                {
                    log::warn("Texture format {} ({}x{}, {}D) cannot be compressed for target {}; keeping uncompressed",
                        u32(desc.vkFormat),
                        desc.width,
                        desc.height,
                        desc.dimensions,
                        u32(options.target.textureCompression));
                }

                return true;
            }
        }

        log::warn("Unsupported texture compression target {} for format {} ({}x{}, {}D); keeping uncompressed",
            u32(options.target.textureCompression),
            u32(desc.vkFormat),
            desc.width,
            desc.height,
            desc.dimensions);

        return true;
    }

    bool is_cutout_texture(const texture& tex)
    {
        const texture_desc desc = tex.get_description();

        if (desc.dimensions != 2 || desc.width == 0 || desc.height == 0 || desc.numLevels == 0)
        {
            return false;
        }

        const span<const byte> mip0 = tex.get_data(0, 0, 0);
        const auto* srcBytes = reinterpret_cast<const u8*>(mip0.data());

        usize transparentCount{};
        usize translucentCount{};
        usize opaqueCount{};

        const auto classifyAlpha = [&](u8 a)
        {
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
        };

        switch (desc.vkFormat)
        {
        case texture_format::r8g8b8a8_unorm:
        case texture_format::r8g8b8a8_srgb: {
            const u32 rowPitch = tex.get_row_pitch(0);

            for (u32 y = 0; y < desc.height; ++y)
            {
                const u8* row = srcBytes + usize(y) * rowPitch;

                for (u32 x = 0; x < desc.width; ++x)
                {
                    classifyAlpha(row[usize(x) * 4u + 3u]);
                }
            }
            break;
        }

        case texture_format::bc1_rgba_unorm_block:
        case texture_format::bc1_rgba_srgb_block:
        case texture_format::bc2_unorm_block:
        case texture_format::bc2_srgb_block:
        case texture_format::bc3_unorm_block:
        case texture_format::bc3_srgb_block:
        case texture_format::bc7_unorm_block:
        case texture_format::bc7_srgb_block: {
            const u32 blocksX = (desc.width + 3u) / 4u;
            const u32 blocksY = (desc.height + 3u) / 4u;

            u32 blockSize = BCDEC_BC7_BLOCK_SIZE;

            if (desc.vkFormat == texture_format::bc1_rgba_unorm_block ||
                desc.vkFormat == texture_format::bc1_rgba_srgb_block)
            {
                blockSize = BCDEC_BC1_BLOCK_SIZE;
            }

            u8 blockPixels[4 * 4 * 4];

            for (u32 by = 0; by < blocksY; ++by)
            {
                const u32 maxPy = min(4u, desc.height - by * 4u);

                for (u32 bx = 0; bx < blocksX; ++bx)
                {
                    const u32 maxPx = min(4u, desc.width - bx * 4u);
                    const u8* srcBlock = srcBytes + usize(by * blocksX + bx) * blockSize;

                    switch (desc.vkFormat)
                    {
                    case texture_format::bc1_rgba_unorm_block:
                    case texture_format::bc1_rgba_srgb_block:
                        bcdec_bc1(srcBlock, blockPixels, 4 * 4);
                        break;
                    case texture_format::bc2_unorm_block:
                    case texture_format::bc2_srgb_block:
                        bcdec_bc2(srcBlock, blockPixels, 4 * 4);
                        break;
                    case texture_format::bc3_unorm_block:
                    case texture_format::bc3_srgb_block:
                        bcdec_bc3(srcBlock, blockPixels, 4 * 4);
                        break;
                    case texture_format::bc7_unorm_block:
                    case texture_format::bc7_srgb_block:
                        bcdec_bc7(srcBlock, blockPixels, 4 * 4);
                        break;
                    default:
                        break;
                    }

                    for (u32 py = 0; py < maxPy; ++py)
                    {
                        for (u32 px = 0; px < maxPx; ++px)
                        {
                            classifyAlpha(blockPixels[(py * 4u + px) * 4u + 3u]);
                        }
                    }
                }
            }
            break;
        }

        default:
            return false;
        }

        const usize total = usize(desc.width) * usize(desc.height);
        return transparentCount > 0 && opaqueCount > 0 && (translucentCount * 5u < total);
    }
}
