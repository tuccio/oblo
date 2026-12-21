#pragma once

#include "renderer/constants.slang"
#include "renderer/math.slang"

/// Samples a disk of given radius.
public float2 random_sample_uniform_disk(float radius, float2 u)
{
    const float2 offset = 2.0f * u - float2(1.0f, 1.0f);

    if (offset.x == 0.0f && offset.y == 0.0f)
    {
        return float2(0.0f, 0.0f);
    }

    float theta;
    float r;

    if (abs(offset.x) > abs(offset.y))
    {
        r = offset.x;
        theta = 0.25f * FLOAT_PI * (offset.y / offset.x);
    }
    else
    {
        r = offset.y;
        theta = 0.5f * FLOAT_PI - 0.25f * FLOAT_PI * (offset.x / offset.y);
    }

    return r * radius * float2(cos(theta), sin(theta));
}

/// Samples a disk of given radius oriented with the given normal.
public float3 random_sample_uniform_disk(float radius, float3 N, float2 u)
{
    const float2 disk = random_sample_uniform_disk(radius, u);

    float3 T = cross(N, pick_orthogonal(N));
    const float3 B = cross(T, N);
    T = cross(B, N);

    return T * disk.x + B * disk.y;
}
