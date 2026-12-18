#include <oblo/scene/editor/texture_viewer.hpp>

#include <oblo/core/dynamic_array.hpp>
#include <oblo/core/service_registry.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/core/utility.hpp>
#include <oblo/editor/service_context.hpp>
#include <oblo/editor/services/incremental_id_pool.hpp>
#include <oblo/editor/ui/ui_shell.hpp>
#include <oblo/editor/window_manager.hpp>
#include <oblo/editor/window_update_context.hpp>
#include <oblo/resource/resource_ptr.hpp>
#include <oblo/resource/resource_registry.hpp>
#include <oblo/scene/resources/texture.hpp>
#include <oblo/scene/resources/texture_format.hpp>
#include <oblo/scene/resources/traits.hpp>

#include <bcdec.h>

#include <cmath>
#include <cstring>

namespace oblo::editor
{
    namespace
    {
        struct format_info
        {
            const char* name;
            bool compressed;
        };

        format_info get_format_info(texture_format format)
        {
            switch (format)
            {
            case texture_format::r8_unorm:
                return {"R8_UNORM", false};
            case texture_format::r8g8_unorm:
                return {"R8G8_UNORM", false};
            case texture_format::r8g8b8_unorm:
                return {"R8G8B8_UNORM", false};
            case texture_format::r8g8b8a8_unorm:
                return {"R8G8B8A8_UNORM", false};
            case texture_format::r8g8b8a8_srgb:
                return {"R8G8B8A8_SRGB", false};
            case texture_format::b8g8r8a8_unorm:
                return {"B8G8R8A8_UNORM", false};
            case texture_format::b8g8r8a8_srgb:
                return {"B8G8R8A8_SRGB", false};
            case texture_format::r16_unorm:
                return {"R16_UNORM", false};
            case texture_format::r32_sfloat:
                return {"R32_SFLOAT", false};
            case texture_format::r32g32_sfloat:
                return {"R32G32_SFLOAT", false};
            case texture_format::r32g32b32_sfloat:
                return {"R32G32B32_SFLOAT", false};
            case texture_format::r32g32b32a32_sfloat:
                return {"R32G32B32A32_SFLOAT", false};
            case texture_format::bc1_rgb_unorm_block:
                return {"BC1_RGB_UNORM", true};
            case texture_format::bc1_rgb_srgb_block:
                return {"BC1_RGB_SRGB", true};
            case texture_format::bc1_rgba_unorm_block:
                return {"BC1_RGBA_UNORM", true};
            case texture_format::bc1_rgba_srgb_block:
                return {"BC1_RGBA_SRGB", true};
            case texture_format::bc2_unorm_block:
                return {"BC2_UNORM", true};
            case texture_format::bc2_srgb_block:
                return {"BC2_SRGB", true};
            case texture_format::bc3_unorm_block:
                return {"BC3_UNORM", true};
            case texture_format::bc3_srgb_block:
                return {"BC3_SRGB", true};
            case texture_format::bc4_unorm_block:
                return {"BC4_UNORM", true};
            case texture_format::bc4_snorm_block:
                return {"BC4_SNORM", true};
            case texture_format::bc5_unorm_block:
                return {"BC5_UNORM", true};
            case texture_format::bc5_snorm_block:
                return {"BC5_SNORM", true};
            case texture_format::bc6h_ufloat_block:
                return {"BC6H_UFLOAT", true};
            case texture_format::bc6h_sfloat_block:
                return {"BC6H_SFLOAT", true};
            case texture_format::bc7_unorm_block:
                return {"BC7_UNORM", true};
            case texture_format::bc7_srgb_block:
                return {"BC7_SRGB", true};
            default:
                return {"Unknown", false};
            }
        }

        u8 tonemap_to_u8(f32 v)
        {
            if (!(v > 0.f))
            {
                return 0;
            }

            const f32 mapped = v / (1.f + v);
            const f32 gamma = std::pow(mapped, 1.f / 2.2f);
            return u8(min(max(gamma * 255.f + 0.5f, 0.f), 255.f));
        }

        void format_byte_size(string_builder& out, usize bytes)
        {
            if (bytes >= 1024u * 1024u)
            {
                out.format("{:.2f} MB", f64(bytes) / (1024.0 * 1024.0));
            }
            else if (bytes >= 1024u)
            {
                out.format("{:.2f} KB", f64(bytes) / 1024.0);
            }
            else
            {
                out.format("{} B", bytes);
            }
        }

        bool decode_mip_to_rgba8(
            const texture& tex, u32 level, u32 face, u32 layer, dynamic_array<byte>& outRgba, u32& outW, u32& outH)
        {
            const texture_desc desc = tex.get_description();
            outW = max(1u, desc.width >> level);
            outH = max(1u, desc.height >> level);

            const span<const byte> srcData = tex.get_data(level, face, layer);

            if (srcData.empty())
            {
                return false;
            }

            outRgba.resize(usize(outW) * usize(outH) * 4u);
            auto* dst = reinterpret_cast<u8*>(outRgba.data());
            const auto* src = reinterpret_cast<const u8*>(srcData.data());

            const u32 srcRowPitch = tex.get_row_pitch(level);

            switch (desc.vkFormat)
            {
            case texture_format::r8_unorm:
                for (u32 y = 0; y < outH; ++y)
                {
                    const u8* row = src + usize(y) * srcRowPitch;
                    for (u32 x = 0; x < outW; ++x)
                    {
                        u8* p = dst + (usize(y) * outW + x) * 4u;
                        p[0] = row[x];
                        p[1] = row[x];
                        p[2] = row[x];
                        p[3] = 255;
                    }
                }
                return true;

            case texture_format::r8g8_unorm:
                for (u32 y = 0; y < outH; ++y)
                {
                    const u8* row = src + usize(y) * srcRowPitch;
                    for (u32 x = 0; x < outW; ++x)
                    {
                        u8* p = dst + (usize(y) * outW + x) * 4u;
                        p[0] = row[usize(x) * 2u + 0u];
                        p[1] = row[usize(x) * 2u + 1u];
                        p[2] = 0;
                        p[3] = 255;
                    }
                }
                return true;

            case texture_format::r8g8b8_unorm:
                for (u32 y = 0; y < outH; ++y)
                {
                    const u8* row = src + usize(y) * srcRowPitch;
                    for (u32 x = 0; x < outW; ++x)
                    {
                        u8* p = dst + (usize(y) * outW + x) * 4u;
                        p[0] = row[usize(x) * 3u + 0u];
                        p[1] = row[usize(x) * 3u + 1u];
                        p[2] = row[usize(x) * 3u + 2u];
                        p[3] = 255;
                    }
                }
                return true;

            case texture_format::r8g8b8a8_unorm:
            case texture_format::r8g8b8a8_srgb:
                for (u32 y = 0; y < outH; ++y)
                {
                    std::memcpy(dst + usize(y) * outW * 4u, src + usize(y) * srcRowPitch, usize(outW) * 4u);
                }
                return true;

            case texture_format::b8g8r8a8_unorm:
            case texture_format::b8g8r8a8_srgb:
                for (u32 y = 0; y < outH; ++y)
                {
                    const u8* row = src + usize(y) * srcRowPitch;
                    for (u32 x = 0; x < outW; ++x)
                    {
                        u8* p = dst + (usize(y) * outW + x) * 4u;
                        p[0] = row[usize(x) * 4u + 2u];
                        p[1] = row[usize(x) * 4u + 1u];
                        p[2] = row[usize(x) * 4u + 0u];
                        p[3] = row[usize(x) * 4u + 3u];
                    }
                }
                return true;

            case texture_format::r32_sfloat:
            case texture_format::r32g32_sfloat:
            case texture_format::r32g32b32_sfloat:
            case texture_format::r32g32b32a32_sfloat: {
                const u32 ch = desc.vkFormat == texture_format::r32_sfloat ? 1u
                    : desc.vkFormat == texture_format::r32g32_sfloat       ? 2u
                    : desc.vkFormat == texture_format::r32g32b32_sfloat    ? 3u
                                                                           : 4u;
                for (u32 y = 0; y < outH; ++y)
                {
                    const auto* row = reinterpret_cast<const f32*>(src + usize(y) * srcRowPitch);
                    for (u32 x = 0; x < outW; ++x)
                    {
                        const f32* fp = row + usize(x) * ch;
                        u8* p = dst + (usize(y) * outW + x) * 4u;
                        p[0] = tonemap_to_u8(fp[0]);
                        p[1] = ch >= 2 ? tonemap_to_u8(fp[1]) : p[0];
                        p[2] = ch >= 3 ? tonemap_to_u8(fp[2]) : (ch == 1 ? p[0] : u8{0});
                        p[3] = 255;
                    }
                }
                return true;
            }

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
            case texture_format::bc7_srgb_block: {
                const u32 blocksX = (outW + 3u) / 4u;
                const u32 blocksY = (outH + 3u) / 4u;
                const bool isBc1 = desc.vkFormat == texture_format::bc1_rgb_unorm_block ||
                    desc.vkFormat == texture_format::bc1_rgb_srgb_block ||
                    desc.vkFormat == texture_format::bc1_rgba_unorm_block ||
                    desc.vkFormat == texture_format::bc1_rgba_srgb_block;
                const bool isBc4 = desc.vkFormat == texture_format::bc4_unorm_block ||
                    desc.vkFormat == texture_format::bc4_snorm_block;
                const u32 blockBytes = (isBc1 || isBc4) ? 8u : 16u;

                u8 rgbaBlock[4 * 4 * 4];
                u8 rgBlock[4 * 4 * 2];
                u8 rBlock[4 * 4];
                f32 floatBlock[4 * 4 * 3];

                for (u32 by = 0; by < blocksY; ++by)
                {
                    for (u32 bx = 0; bx < blocksX; ++bx)
                    {
                        const u8* blockPtr = src + usize(by * blocksX + bx) * blockBytes;

                        if (isBc1)
                        {
                            bcdec_bc1(blockPtr, rgbaBlock, 4 * 4);
                        }
                        else if (desc.vkFormat == texture_format::bc2_unorm_block ||
                            desc.vkFormat == texture_format::bc2_srgb_block)
                        {
                            bcdec_bc2(blockPtr, rgbaBlock, 4 * 4);
                        }
                        else if (desc.vkFormat == texture_format::bc3_unorm_block ||
                            desc.vkFormat == texture_format::bc3_srgb_block)
                        {
                            bcdec_bc3(blockPtr, rgbaBlock, 4 * 4);
                        }
                        else if (isBc4)
                        {
                            bcdec_bc4(blockPtr, rBlock, 4);
                            for (u32 k = 0; k < 16; ++k)
                            {
                                rgbaBlock[k * 4 + 0] = rBlock[k];
                                rgbaBlock[k * 4 + 1] = rBlock[k];
                                rgbaBlock[k * 4 + 2] = rBlock[k];
                                rgbaBlock[k * 4 + 3] = 255;
                            }
                        }
                        else if (desc.vkFormat == texture_format::bc5_unorm_block ||
                            desc.vkFormat == texture_format::bc5_snorm_block)
                        {
                            bcdec_bc5(blockPtr, rgBlock, 4 * 2);
                            for (u32 k = 0; k < 16; ++k)
                            {
                                rgbaBlock[k * 4 + 0] = rgBlock[k * 2 + 0];
                                rgbaBlock[k * 4 + 1] = rgBlock[k * 2 + 1];
                                rgbaBlock[k * 4 + 2] = 0;
                                rgbaBlock[k * 4 + 3] = 255;
                            }
                        }
                        else if (desc.vkFormat == texture_format::bc6h_ufloat_block ||
                            desc.vkFormat == texture_format::bc6h_sfloat_block)
                        {
                            const int isSigned = desc.vkFormat == texture_format::bc6h_sfloat_block ? 1 : 0;
                            bcdec_bc6h_float(blockPtr, floatBlock, 4 * 3, isSigned);
                            for (u32 k = 0; k < 16; ++k)
                            {
                                rgbaBlock[k * 4 + 0] = tonemap_to_u8(floatBlock[k * 3 + 0]);
                                rgbaBlock[k * 4 + 1] = tonemap_to_u8(floatBlock[k * 3 + 1]);
                                rgbaBlock[k * 4 + 2] = tonemap_to_u8(floatBlock[k * 3 + 2]);
                                rgbaBlock[k * 4 + 3] = 255;
                            }
                        }
                        else
                        {
                            bcdec_bc7(blockPtr, rgbaBlock, 4 * 4);
                        }

                        for (u32 py = 0; py < 4u; ++py)
                        {
                            const u32 y = by * 4u + py;
                            if (y >= outH)
                            {
                                break;
                            }

                            const u32 copyW = min(4u, outW - bx * 4u);
                            std::memcpy(dst + (usize(y) * outW + bx * 4u) * 4u,
                                rgbaBlock + usize(py) * 16u,
                                usize(copyW) * 4u);
                        }
                    }
                }
                return true;
            }

            default:
                return false;
            }
        }
    }

    class texture_viewer_window final
    {
    public:
        texture_viewer_window(const resource_registry& resourceRegistry, uuid resourceId);
        ~texture_viewer_window();

        bool init(const window_update_context& ctx);
        bool update(const window_update_context& ctx);

    private:
        const resource_registry* m_resourceRegistry{};
        incremental_id_pool* m_idPool{};
        u32 m_id{};
        uuid m_resourceId{};
        resource_ptr<texture> m_texturePtr{};
        u32 m_selectedMip{};
        vec2 m_panOffset{};
        bool m_isPanning{};
        dynamic_array<h32<ui::texture>> m_mipPreviewTextures;
    };

    texture_viewer_window::texture_viewer_window(const resource_registry& resourceRegistry, uuid resourceId) :
        m_resourceRegistry{&resourceRegistry}, m_resourceId{resourceId}
    {
    }

    texture_viewer_window::~texture_viewer_window()
    {
        if (m_idPool)
        {
            m_idPool->release<texture_viewer_window>(m_id);
        }
    }

    bool texture_viewer_window::init(const window_update_context& ctx)
    {
        m_idPool = ctx.services.find<incremental_id_pool>();

        if (!m_idPool)
        {
            return false;
        }

        m_id = m_idPool->acquire<texture_viewer_window>();

        const resource_ptr<texture> texPtr = m_resourceRegistry->get_resource(m_resourceId).as<texture>();

        if (!texPtr)
        {
            return false;
        }

        m_texturePtr = texPtr;
        m_texturePtr.load_start_async();

        return true;
    }

    bool texture_viewer_window::update(const window_update_context& ctx)
    {
        bool isOpen{true};
        auto* const shell = ctx.services.find<ui_shell>();
        if (!shell)
        {
            return isOpen;
        }

        string_builder builder;
        builder.format("texture_viewer_{}", m_id);
        const hashed_string_view panelId = builder.as<hashed_string_view>();

        if (shell->begin_panel(panelId, "Texture Viewer", &isOpen, ui::dock_zone::none))
        {
            {
                ui::context& uiCtx = shell->ui();
                const ui::theme& t = uiCtx.get_theme();

                auto root = ui::scroll_area(uiCtx,
                    uiCtx.make_id("tex_viewer_root"),
                    {
                        .backgroundColor = t.panelBg,
                        .borderWidth = 0.f,
                        .cornerRadius = 0.f,
                        .padding = {8.f, 16.f, 8.f, 8.f},
                        .gap = 8.f,
                        .width = ui::percent_size(1.f),
                        .height = ui::percent_size(1.f),
                    });

                if (!m_texturePtr || m_texturePtr.is_invalidated())
                {
                    ui::label(uiCtx,
                        {},
                        "The texture was invalidated, please reload to load the new resource"_hsv,
                        {.textColor = t.accent});

                    if (ui::button(uiCtx, uiCtx.make_id("reload_btn"), "Reload"_hsv))
                    {
                        m_texturePtr = m_resourceRegistry->get_resource(m_resourceId).as<texture>();
                        m_texturePtr.load_start_async();
                        m_mipPreviewTextures.clear();
                        m_selectedMip = 0;
                    }
                }

                if (m_texturePtr.is_successfully_loaded())
                {
                    const texture& tex = *m_texturePtr;
                    const texture_desc desc = tex.get_description();
                    const format_info fmtInfo = get_format_info(desc.vkFormat);

                    if (m_mipPreviewTextures.size() != desc.numLevels)
                    {
                        m_mipPreviewTextures.assign(desc.numLevels, h32<ui::texture>{});
                        m_selectedMip = 0;
                    }

                    // Metadata summary
                    string_builder info;
                    info.format("Format: {} ({})", fmtInfo.name, fmtInfo.compressed ? "Compressed" : "Uncompressed");
                    ui::label(uiCtx, {}, info.as<hashed_string_view>(), {.textColor = t.text});

                    info.clear();
                    info.format("Dimensions: {}x{}  |  Mips: {}  |  Layers: {}  |  Faces: {}  |  Size: ",
                        desc.width,
                        desc.height,
                        desc.numLevels,
                        desc.numLayers,
                        desc.numFaces);
                    format_byte_size(info, tex.get_data().size());
                    ui::label(uiCtx, {}, info.as<hashed_string_view>(), {.textColor = t.textDisabled});

                    // Mipmap selector row
                    {
                        auto mipRow = ui::container_builder{}
                                          .direction(ui::layout_direction::left_to_right)
                                          .gap(4.f)
                                          .width(ui::percent_size(1.f))
                                          .build(uiCtx.get_layout());

                        ui::label(uiCtx, {}, "Mip:"_hsv, {.textColor = t.textDisabled});

                        for (u32 level = 0; level < desc.numLevels; ++level)
                        {
                            uiCtx.push_id(level);
                            string_builder mipLabel;
                            mipLabel.format("{}", level);

                            ui::button_style style{};
                            if (level == m_selectedMip)
                            {
                                style.idleColor = t.accent;
                            }

                            if (ui::button(uiCtx, uiCtx.make_id("mip_btn"), mipLabel.as<hashed_string_view>(), style))
                            {
                                m_selectedMip = level;
                                m_panOffset = {};
                            }
                            uiCtx.pop_id();
                        }
                    }

                    const u32 mipW = max(1u, desc.width >> m_selectedMip);
                    const u32 mipH = max(1u, desc.height >> m_selectedMip);

                    info.clear();
                    info.format("Mip {}: {}x{}  (", m_selectedMip, mipW, mipH);
                    format_byte_size(info, tex.get_data(m_selectedMip, 0, 0).size());
                    info.append(")");
                    ui::label(uiCtx, {}, info.as<hashed_string_view>(), {.textColor = t.textDisabled});

                    // Lazy decode + upload preview texture for the selected mip
                    h32<ui::texture>& previewTex = m_mipPreviewTextures[m_selectedMip];

                    if (!previewTex)
                    {
                        dynamic_array<byte> rgba;
                        u32 decodedW{}, decodedH{};

                        if (decode_mip_to_rgba8(tex, m_selectedMip, 0, 0, rgba, decodedW, decodedH))
                        {
                            previewTex = uiCtx.create_rgba_texture(decodedW, decodedH, rgba);
                        }
                    }

                    if (previewTex)
                    {
                        const ui::layout_id previewId = uiCtx.make_id("tex_preview");
                        {
                            auto previewBox = ui::container_builder{}
                                                  .id(previewId)
                                                  .width(ui::percent_size(1.f))
                                                  .height(ui::percent_size(1.f))
                                                  .background_color(t.windowBg)
                                                  .border_color(t.border)
                                                  .border_width(1.f)
                                                  .clip_children(true)
                                                  .build(uiCtx.get_layout());
                        }

                        ui::rect previewRect{};
                        if (uiCtx.get_last_frame_rect(previewId, previewRect))
                        {
                            if (uiCtx.pressed_id() == previewId && uiCtx.mouse_down_this_frame(mouse_key::left))
                            {
                                m_isPanning = true;
                            }
                            else if (!uiCtx.mouse_down_this_frame(mouse_key::left))
                            {
                                m_isPanning = false;
                            }

                            if (m_isPanning)
                            {
                                m_panOffset.x += uiCtx.mouse_delta().x;
                                m_panOffset.y += uiCtx.mouse_delta().y;
                            }

                            const f32 drawW = f32(mipW);
                            const f32 drawH = f32(mipH);

                            ui::draw_command cmd{};
                            cmd.kind = ui::draw_command_kind::textured_rect;
                            cmd.fill = {1.f, 1.f, 1.f, 1.f};
                            cmd.texturedRect = {
                                .bounds = {previewRect.x + m_panOffset.x, previewRect.y + m_panOffset.y, drawW, drawH},
                                .uvRect = {0.f, 0.f, 1.f, 1.f},
                                .texture = previewTex,
                            };
                            uiCtx.add_draw_command(cmd, &previewRect);
                        }
                    }
                    else
                    {
                        ui::label(uiCtx,
                            {},
                            "Preview unavailable for this texture format"_hsv,
                            {.textColor = t.textDisabled});
                    }
                }
            }

            shell->end_panel();
        }

        if (!isOpen)
        {
            shell->remove_panel(panelId);
        }

        return isOpen;
    }

    expected<> texture_viewer::open(
        window_manager& wm, const resource_registry& resourceRegistry, window_handle parent, uuid resourceId)
    {
        const auto h = wm.create_child_window<texture_viewer_window>(parent, {}, {}, resourceRegistry, resourceId);

        if (!h)
        {
            return "Editor operation failed"_err;
        }

        m_editor = h;

        return no_error;
    }

    void texture_viewer::close(window_manager& wm)
    {
        wm.destroy_window(m_editor);
        m_editor = {};
    }

    window_handle texture_viewer::get_window() const
    {
        return m_editor;
    }
}
