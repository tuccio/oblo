import pathtracing.pathtracing;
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
    const float4 color = texture_sample_2d_lod(b_SkyboxSettings.g_SkyboxTexture, sampler_id.linear_repeat, uv, 0.0f);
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
