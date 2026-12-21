#pragma once

#include "renderer/geometry/volumes.slang"

public struct camera_buffer
{
    public float4x4 view;
    public float4x4 projection;
    public float4x4 viewProjection;
    public float4x4 invViewProjection;
    public float4x4 invProjection;
    public float4x4 lastFrameViewProjection;
    public frustum frustum;
    public float3 position;
    public float near;
    public float3 _padding;
    public float far;
};

public bool camera_depth_no_hit(float depth)
{
    return depth == 0.0f;
}

public float camera_linearize_depth_ndc(camera_buffer camera, float depth)
{
    return -camera.near * camera.far / (camera.near - depth * (camera.far - camera.near));
}

public float3 camera_unproject_world_space(camera_buffer camera, float2 positionNDC, float depth)
{
    const float4 h = mul(camera.invViewProjection, float4(positionNDC, depth, 1.0f));
    return h.xyz / h.w;
}

public float2 screen_to_ndc(uint2 screenPos, uint2 resolution)
{
    return (2.0f * float2(screenPos) + 0.5f) / float2(resolution) - 1.0f;
}

public float3 camera_ray_direction(camera_buffer camera, float2 positionNDC)
{
    const float3 screenPosWS = camera_unproject_world_space(camera, positionNDC, 0.0f);
    return normalize(screenPosWS - camera.position);
}
