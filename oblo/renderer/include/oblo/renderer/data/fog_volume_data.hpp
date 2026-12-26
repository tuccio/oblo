#pragma once

#include <oblo/math/mat4.hpp>
#include <oblo/math/vec3.hpp>

namespace oblo
{
    // Must match fog_volume_data in fog_common.slang (std430 layout, 96 bytes).
    struct fog_volume_data
    {
        mat4 worldToLocal;
        vec3 scattering;
        f32 extinction;
        f32 edgeFalloff;
        u32 shape;
        u32 _padding[2];
    };
}
