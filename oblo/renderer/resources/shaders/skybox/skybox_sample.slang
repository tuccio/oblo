module skybox_sample;

import renderer.geometry.ray;
import renderer.textures;
import skybox.skybox_utility;

public float4 skybox_sample_screenspace(
    uint skyboxTexture, float3 skyboxMultiplier, ray cameraRay, uint2 screenPos, uint2 resolution)
{
    const float2 uv = skybox_uv_from_ray_direction(cameraRay.direction);
    const float4 color = texture_sample_2d_lod(skyboxTexture, OBLO_SAMPLER_LINEAR_REPEAT, uv, 0.0f);
    return float4(color.xyz * skyboxMultiplier, 1.0f);
}
