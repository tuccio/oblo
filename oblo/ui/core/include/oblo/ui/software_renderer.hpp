#pragma once

#include <oblo/core/span.hpp>
#include <oblo/core/types.hpp>
#include <oblo/ui/ui.hpp>

namespace oblo::ui
{
    enum class pixel_format : u8
    {
        bgra8,
        rgba8,
    };

    struct software_render_target
    {
        u32* pixels{};
        u32 width{};
        u32 height{};
        u32 stridePixels{};
        pixel_format format{pixel_format::bgra8};
    };

    void render_software(const software_render_target& target,
        color clearColor,
        span<const draw_command> commands,
        span<const texture> textures);
}
