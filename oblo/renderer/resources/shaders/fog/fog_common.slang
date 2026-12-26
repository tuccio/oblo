module fog_common;

import renderer.camera;
import renderer.constants;

// Must match fog_settings_buffer in environment_provider.cpp (std140 layout).
public struct fog_settings
{
    public float3 scattering;
    public float extinction;
    public float heightFalloff;
    public float baseHeight;
    public float anisotropy;
    public float maxDistance;
    public uint3 gridSize;
    public uint volumeCount;
};

// Must match fog_volume_data in fog_volume_data.hpp (std430 layout, 96 bytes).
public struct fog_volume_data
{
    public float4x4 worldToLocal;
    public float3 scattering;
    public float extinction;
    public float edgeFalloff;
    public uint shape; // 0 = box, 1 = sphere
    public uint2 _padding;
};

public float fog_volume_weight(fog_volume_data volume, float3 worldPos)
{
    const float3 localPos = mul(volume.worldToLocal, float4(worldPos, 1.0f)).xyz;

    // Normalized distance in [0, 1] inside unit box [-0.5, 0.5]^3 or sphere r=0.5.
    float distNorm;
    if (volume.shape == 1u)
    {
        distNorm = length(localPos) * 2.0f;
    }
    else
    {
        const float3 a = abs(localPos) * 2.0f;
        distNorm = max(a.x, max(a.y, a.z));
    }

    if (distNorm >= 1.0f)
    {
        return 0.0f;
    }

    const float falloff = saturate(volume.edgeFalloff);
    if (falloff <= 1e-4f)
    {
        return 1.0f;
    }

    return smoothstep(1.0f, 1.0f - falloff, distNorm);
}

public float fog_near_plane(camera_buffer camera)
{
    return max(camera.near, 0.1f);
}

public float fog_far_plane(camera_buffer camera, fog_settings settings)
{
    return max(settings.maxDistance, fog_near_plane(camera) + 1.0f);
}

// Exponential (logarithmic) depth slicing matching Hillaire 2015 / Frostbite.
public float fog_slice_to_linear_depth(float zNorm, float nearPlane, float farPlane)
{
    return nearPlane * exp(log(farPlane / nearPlane) * saturate(zNorm));
}

public float fog_linear_depth_to_slice(float linearDepth, float nearPlane, float farPlane)
{
    const float d = clamp(linearDepth, nearPlane, farPlane);
    return log(d / nearPlane) / log(farPlane / nearPlane);
}

public float fog_view_depth(camera_buffer camera, float3 worldPos)
{
    return abs(mul(camera.view, float4(worldPos, 1.0f)).z);
}

public float fog_view_z_cos(camera_buffer camera, float3 rayDirWS)
{
    return max(abs(mul(camera.view, float4(rayDirWS, 0.0f)).z), 1e-4f);
}

public float3 fog_froxel_to_world_pos(
    float3 froxelUVW, camera_buffer camera, float nearPlane, float farPlane, out float3 rayDirWS)
{
    const float2 ndc = froxelUVW.xy * 2.0f - 1.0f;
    rayDirWS = camera_ray_direction(camera, ndc);
    const float viewDepth = fog_slice_to_linear_depth(froxelUVW.z, nearPlane, farPlane);
    const float rayDist = viewDepth / fog_view_z_cos(camera, rayDirWS);
    return camera.position + rayDirWS * rayDist;
}

public bool fog_world_pos_to_prev_uvw(
    float3 worldPos, camera_buffer camera, float nearPlane, float farPlane, out float3 prevUVW)
{
    const float4 prevClip = mul(camera.lastFrameViewProjection, float4(worldPos, 1.0f));
    if (prevClip.w <= 0.0f)
    {
        prevUVW = float3(0.0f);
        return false;
    }

    const float2 prevNDC = prevClip.xy / prevClip.w;
    const float2 prevUV = prevNDC * 0.5f + 0.5f;
    const float prevSlice = fog_linear_depth_to_slice(prevClip.w, nearPlane, farPlane);

    if (prevUV.x < 0.0f || prevUV.x > 1.0f || prevUV.y < 0.0f || prevUV.y > 1.0f || prevClip.w < nearPlane * 0.99f ||
        prevClip.w > farPlane * 1.01f)
    {
        prevUVW = float3(0.0f);
        return false;
    }

    prevUVW = float3(prevUV, saturate(prevSlice));
    return true;
}

// Henyey-Greenstein phase function.
public float fog_henyey_greenstein(float cosTheta, float g)
{
    const float clampedG = clamp(g, -0.95f, 0.95f);
    const float g2 = clampedG * clampedG;
    const float denom = 1.0f + g2 - 2.0f * clampedG * cosTheta;
    return (1.0f - g2) / (4.0f * FLOAT_PI * max(denom * sqrt(max(denom, 1e-6f)), 1e-6f));
}

// Exponential height fog density multiplier. Constant below baseHeight, decays above.
public float fog_evaluate_height_density(fog_settings settings, float worldY)
{
    const float heightOffset = max(worldY - settings.baseHeight, 0.0f);
    return exp(-heightOffset * max(settings.heightFalloff, 0.0f));
}

public float fog_interleaved_gradient_noise(float2 pixelPos, uint frameIndex)
{
    const float2 jittered = pixelPos + float(frameIndex & 63u) * float2(47.0f, 17.0f) * 0.695f;
    return frac(52.9829189f * frac(dot(jittered, float2(0.06711056f, 0.00583715f))));
}
