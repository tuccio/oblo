#include <oblo/ui/renderer/ui_layout_atlas_cache.hpp>

#include <oblo/core/span.hpp>
#include <oblo/core/utility.hpp>
#include <oblo/gpu/enums.hpp>
#include <oblo/gpu/staging_buffer.hpp>
#include <oblo/renderer/graph/enums.hpp>
#include <oblo/renderer/graph/frame_graph_context.hpp>
#include <oblo/renderer/graph/pins.hpp>

#include <cstring>

namespace oblo
{
    namespace
    {
        gpu::image_format to_gpu_format(ui::texture_format format)
        {
            switch (format)
            {
            case ui::texture_format::r8_unorm:
                return gpu::image_format::r8_unorm;
            case ui::texture_format::rgba8_unorm:
                return gpu::image_format::r8g8b8a8_unorm;
            case ui::texture_format::rgba8_srgb:
                return gpu::image_format::r8g8b8a8_srgb;
            default:
                return gpu::image_format::r8_unorm;
            }
        }

        u32 bytes_per_pixel(ui::texture_format format)
        {
            return (format == ui::texture_format::rgba8_unorm || format == ui::texture_format::rgba8_srgb) ? 4u : 1u;
        }

        const ui::texture* find_texture(span<const ui::texture> textures, h32<ui::texture> id)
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
    }

    void ui_atlas_cache::begin_frame()
    {
        m_frameScoped = true;
        m_syncedThisFrame = false;
    }

    void ui_atlas_cache::sync(const frame_graph_build_context& ctx,
        span<const ui::texture> textures,
        span<const ui::texture_command> commands)
    {
        m_resident.clear();

        if (m_frameScoped && m_syncedThisFrame)
        {
            return;
        }

        if (m_frameScoped)
        {
            m_syncedThisFrame = true;
        }

        m_transferPass = {};
        m_uploads.clear();
        frame_graph_pass_builder<transfer_pass_instance> transferPass{};

        for (const auto& cmd : commands)
        {
            switch (cmd.kind)
            {
            case ui::texture_command_kind::create: {
                if (const auto existing = m_atlases.find(cmd.create.id); existing != m_atlases.end())
                {
                    ctx.destroy_retained_texture(existing->second.texture);
                }

                const h32 retained = ctx.create_retained_texture(
                    {
                        .width = cmd.create.width,
                        .height = cmd.create.height,
                        .format = to_gpu_format(cmd.create.format),
                        .debugLabel = "UI::Atlas",
                    },
                    texture_usage::transfer_destination | texture_usage::shader_read);

                const bool isRgba = cmd.create.format == ui::texture_format::rgba8_unorm ||
                    cmd.create.format == ui::texture_format::rgba8_srgb;

                m_atlases[cmd.create.id] = {retained, isRgba};
            }
            break;

            case ui::texture_command_kind::update: {
                const auto it = m_atlases.find(cmd.update.id);

                if (it == m_atlases.end())
                {
                    break;
                }

                const ui::texture* const texturePtr = find_texture(textures, cmd.update.id);

                if (!texturePtr)
                {
                    break;
                }

                const u32 x = cmd.update.x;
                const u32 y = cmd.update.y;
                const u32 w = cmd.update.width;
                const u32 h = cmd.update.height;

                if (w == 0 || h == 0)
                {
                    break;
                }

                if (!transferPass)
                {
                    transferPass = ctx.transfer_pass();
                    m_transferPass = transferPass.get();
                }

                const pin::texture resource = ctx.get_resource(it->second.texture);

                transferPass.acquire(resource, texture_usage::transfer_destination);

                const u32 bpp = bytes_per_pixel(texturePtr->format);
                const u32 rowPitch = texturePtr->rowPitch;
                const auto* const src = texturePtr->data.data();

                gpu::staging_buffer_span staged{};
                if (x == 0 && w * bpp == rowPitch)
                {
                    staged = ctx.stage_upload_image(as_bytes(span<const u8>{&src[y * rowPitch], w * h * bpp}), bpp);
                }
                else
                {
                    m_subRectScratch.resize_default(w * h * bpp);

                    for (u32 row = 0; row < h; ++row)
                    {
                        const u8* const srcRow = &src[(y + row) * rowPitch + x * bpp];
                        std::memcpy(&m_subRectScratch[row * w * bpp], srcRow, w * bpp);
                    }

                    staged = ctx.stage_upload_image(as_bytes(span{m_subRectScratch}), bpp);
                }

                m_uploads.push_back({resource, staged, x, y, w, h});
            }
            break;

            case ui::texture_command_kind::destroy: {
                const auto it = m_atlases.find(cmd.destroy.id);

                if (it != m_atlases.end())
                {
                    ctx.destroy_retained_texture(it->second.texture);
                    m_atlases.erase(it);
                }
            }
            break;

            default:
                break;
            }
        }
    }

    h32<resident_texture> ui_atlas_cache::get_resident(const frame_graph_build_context& ctx,
        const frame_graph_pass_builder<render_pass_instance>& pass,
        h32<ui::texture> id)
    {
        if (!id)
        {
            return {};
        }

        const auto cached = m_resident.find(id);

        if (cached != m_resident.end())
        {
            return cached->second;
        }

        const auto it = m_atlases.find(id);

        if (it == m_atlases.end())
        {
            return {};
        }

        const h32 t = ctx.get_resource(it->second.texture);
        const h32 resident = pass.acquire_bindless(t, texture_usage::shader_read);
        m_resident.emplace(id, resident);

        return resident;
    }

    bool ui_atlas_cache::is_rgba(h32<ui::texture> id) const
    {
        const auto it = m_atlases.find(id);
        return it != m_atlases.end() && it->second.isRgba;
    }

    void ui_atlas_cache::execute(const frame_graph_execute_context& ctx)
    {
        if (!m_transferPass)
        {
            return;
        }

        if (ctx.begin_pass(m_transferPass))
        {
            for (const auto& upload : m_uploads)
            {
                ctx.upload(upload.resource, upload.staged, upload.x, upload.y, upload.width, upload.height);
            }

            ctx.end_pass();
            m_uploads.clear();
            m_transferPass = {};
        }
    }

    void ui_atlas_cache::clear()
    {
        m_atlases.clear();
        m_resident.clear();
        m_uploads.clear();
        m_subRectScratch.clear();
        m_transferPass = {};
        m_frameScoped = false;
        m_syncedThisFrame = false;
    }
}
