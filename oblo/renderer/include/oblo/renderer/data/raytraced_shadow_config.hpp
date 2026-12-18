#pragma once

#include <oblo/core/types.hpp>
#include <oblo/math/vec3.hpp>

namespace oblo
{
    enum class gpu_light_type : u32;

    struct raytraced_shadow_config
    {
        u32 lightIndex;
        gpu_light_type type;
        vec3 lightDirection;
        f32 shadowPunctualRadius;
        f32 temporalAccumulationFactor;
        f32 depthSigma;
        bool hardShadows;
    };
}