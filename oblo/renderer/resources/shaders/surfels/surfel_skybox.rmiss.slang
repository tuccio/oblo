import renderer.textures;
import skybox.skybox_utility;

struct skybox_settings
{
    float3 g_SkyboxMultiplier;
    uint g_SkyboxTexture;
};

[[vk::binding(3, 0)]] ConstantBuffer<skybox_settings> b_SkyboxSettings;

struct color_payload
{
    float3 hitColor;
    float coneWidth;
    float coneSpreadAngle;
};

[shader("miss")]
void main(inout color_payload payload)
{
    const float2 uv = skybox_uv_from_ray_direction(WorldRayDirection());
    const float4 color = texture_sample_2d_lod(b_SkyboxSettings.g_SkyboxTexture, sampler_id.linear_repeat, uv, 0.0f);
    payload.hitColor = color.xyz * b_SkyboxSettings.g_SkyboxMultiplier;
}
