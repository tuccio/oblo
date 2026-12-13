#pragma once

#include <oblo/core/span.hpp>
#include <oblo/gpu/forward.hpp>
#include <oblo/gpu/staging_buffer.hpp>
#include <oblo/math/vec2u.hpp>
#include <oblo/math/vec4.hpp>
#include <oblo/renderer/graph/forward.hpp>
#include <oblo/renderer/graph/pins.hpp>
#include <oblo/ui/ui.hpp>

#include <oblo/ui/renderer/ui_layout_atlas_cache.hpp>

namespace oblo
{
    // A single UI draw primitive in GPU-friendly form. Matches the std430 layout consumed
    // by the rasterize vertex shader. Solid rectangles use a textureId of 0; textured quads
    // (glyphs) carry the bindless handle of their atlas and a uvRect.
    struct ui_instance
    {
        vec4 rect;         // rect: x,y,w,h; line/triangle: p0.xy, p1.xy
        vec4 color;        // RGBA in [0, 1]
        vec4 borderColor;  // RGBA in [0, 1]
        vec4 cornerRadius; // TL, TR, BR, BL
        vec4 uvRect;       // textured_rect: u,v,uw,vh; triangle: p2.xy, 0, 0
        u32 textureId;     // bindless handle (h32<resident_texture>), or 0
        f32 borderWidth;   // rect: border width; line: thickness
        u32 flags;         // bit 0: RGBA texture, bit 1: line, bit 2: triangle
        u32 pad0;
    };

    static_assert(sizeof(ui_instance) == 96);

    struct ui_draw_batch
    {
        u32 firstInstance;
        u32 instanceCount;
        i32 scissorX;
        i32 scissorY;
        u32 scissorW;
        u32 scissorH;
    };

    struct ui_external_image
    {
        pin::texture texture;
        u32 slot;
    };

    constexpr u32 ui_external_texture_bit = 0x80000000u;

    constexpr h32<ui::texture> make_external_texture_id(u32 slot)
    {
        return h32<ui::texture>{ui_external_texture_bit | slot};
    }

    struct ui_external_image_push_node
    {
        pin::data<u32> inSlot;
        pin::texture inTexture;
        pin::data_sink<ui_external_image> outImageSink;

        void build(const frame_graph_build_context& ctx);
    };

    // Rasterizes flat lists of ui::draw_command (rectangles, borders, textured quads, lines,
    // cubic beziers, filled triangles, scissor clips) into a texture.
    struct ui_layout_render_node
    {
        pin::data<vec2u> inResolution;
        pin::data<span<const ui::draw_command>> inDrawCommands;
        pin::data<span<const ui::texture>> inTextures;
        pin::data<span<const ui::texture_command>> inTextureCommands;
        pin::data<ui_atlas_cache*> inAtlasCache;
        pin::data_sink<ui_external_image> inExternalImages;

        pin::texture outImage;

        pin::buffer instanceBuffer;

        h32<render_pass> rasterizePass;
        h32<render_pass_instance> rasterizePassInstance;
        u32 instanceCount{};
        dynamic_array<ui_instance> instances;
        dynamic_array<h32<resident_texture>> externalTextures;
        dynamic_array<ui_draw_batch> batches;

        void init(const frame_graph_init_context& ctx);
        void build(const frame_graph_build_context& ctx);
        void execute(const frame_graph_execute_context& ctx);
    };
}
