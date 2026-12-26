#pragma once

#include <oblo/core/dynamic_array.hpp>
#include <oblo/core/handle.hpp>
#include <oblo/core/span.hpp>
#include <oblo/core/types.hpp>
#include <oblo/core/unordered_map.hpp>
#include <oblo/gpu/staging_buffer.hpp>
#include <oblo/renderer/graph/forward.hpp>
#include <oblo/renderer/graph/pins.hpp>
#include <oblo/ui/texture.hpp>

namespace oblo
{
    class frame_graph_build_context;
    class frame_graph_execute_context;

    struct ui_atlas_cache
    {
    public:
        void begin_frame();

        void sync(const frame_graph_build_context& ctx,
            span<const ui::texture> textures,
            span<const ui::texture_command> commands);

        h32<resident_texture> get_resident(const frame_graph_build_context& ctx,
            const frame_graph_pass_builder<render_pass_instance>& pass,
            h32<ui::texture> id);

        bool is_rgba(h32<ui::texture> id) const;

        // Runs the pending atlas uploads queued during sync(). Call once per frame from the
        // render node's execute().
        void execute(const frame_graph_execute_context& ctx);

        // Drops all owned atlases. Must be called before the owning frame graph is destroyed.
        void clear();

    private:
        struct pending_upload
        {
            pin::texture resource;
            gpu::staging_buffer_span staged;
            u32 x;
            u32 y;
            u32 width;
            u32 height;
        };

        struct atlas_entry
        {
            h32<retained_texture> texture;
            bool isRgba{};
        };

        unordered_map<h32<ui::texture>, atlas_entry, hash<h32<ui::texture>>> m_atlases;
        unordered_map<h32<ui::texture>, h32<resident_texture>, hash<h32<ui::texture>>> m_resident;

        dynamic_array<pending_upload> m_uploads;
        dynamic_array<u8> m_subRectScratch;

        h32<transfer_pass_instance> m_transferPass;
        bool m_frameScoped{};
        bool m_syncedThisFrame{};
    };
}
