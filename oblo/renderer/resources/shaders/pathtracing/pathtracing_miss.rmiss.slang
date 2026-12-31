import pathtracing.pathtracing;
import renderer.constants;
import renderer.textures;
import skybox.skybox_utility;

struct skybox_settings
{
    float3 g_SkyboxMultiplier;
    uint g_SkyboxTexture;
};

[[vk::binding(3, 0)]]
ConstantBuffer<skybox_settings> b_SkyboxSettings;

[shader("miss")]
void main(inout pathtracing_payload payload)
{
    const float2 uv = skybox_uv_from_ray_direction(WorldRayDirection());
    // Keep primary rays and sharp specular/glass reflections crisp at mip 0;
    // scale coneSpreadAngle by skybox width / (2 * PI) for equirectangular texel footprint.
    float lod = 0.0f;
    if (payload.depth > 0u)
    {
        if (payload.primaryIsSpecular)
        {
            const uint2 skyDims = texture_get_dimensions_2d(b_SkyboxSettings.g_SkyboxTexture);
            const float texelsPerRadian = float(max(skyDims.x, 1u)) * (0.5f * FLOAT_INV_PI);
            lod = clamp(log2(max(payload.coneSpreadAngle * texelsPerRadian, 1.0f)), 0.0f, 5.0f);
        }
        else
        {
            lod = 2.0f;
        }
    }
    const float4 color = texture_sample_2d_lod(b_SkyboxSettings.g_SkyboxTexture, sampler_id.linear_repeat, uv, lod);
    const float3 skyRadiance = color.xyz * b_SkyboxSettings.g_SkyboxMultiplier;

    if (payload.depth == 0u)
    {
        payload.primaryAlbedo = float3(0.0f);
        payload.primaryEmissive = skyRadiance;
        payload.primaryHit = false;
    }
    else if (payload.primaryIsSpecular)
    {
        payload.specRadiance += payload.throughput * skyRadiance;
    }
    else
    {
        payload.diffRadiance += payload.throughput * skyRadiance;
    }

    payload.done = true;
}
