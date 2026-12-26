#pragma once

#include <oblo/math/vec3.hpp>

namespace oblo
{
    struct fog_settings
    {
        vec3 albedo{};
        f32 density{};
        f32 absorption{};
        f32 heightFalloff{};
        f32 baseHeight{};
        f32 anisotropy{0.3f};
        f32 maxDistance{100.f};
        u32 gridWidth{160u};
        u32 gridHeight{90u};
        u32 gridDepth{128u};
    };
}
