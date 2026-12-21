import deferred.gbuffer;
import renderer.camera;
import renderer.geometry.ray;
import renderer.lights;
import renderer.quad;
import renderer.shading.pbr;
import renderer.textures;
import skybox.skybox_sample;
import surfels.contribution;
import surfels.surfel_data;

struct skybox_settings
{
    float3 g_SkyboxMultiplier;
    uint g_SkyboxTexture;
};

[[vk::binding(0, 0)]] ConstantBuffer<light_config> b_LightConfig;
[[vk::binding(1, 0)]] StructuredBuffer<light_data> b_LightData;
[[vk::binding(2, 0)]] StructuredBuffer<uint> b_ShadowMaps;
[[vk::binding(3, 0)]] ConstantBuffer<skybox_settings> b_SkyboxSettings;

[[vk::binding(16, 0)]] ConstantBuffer<camera_buffer> b_CameraBuffer;

[[vk::binding(12, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> t_InGBuffer0;
[[vk::binding(13, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> t_InGBuffer1;
[[vk::binding(14, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> t_InGBuffer2;
[[vk::binding(15, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> t_InGBuffer3;

[[vk::binding(10, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> t_OutShadedImage;

[[vk::binding(5, 0)]] Texture2D<float4> t_InAmbientOcclusion;

[[vk::binding(SURFEL_DATA_BINDING, 0)]] StructuredBuffer<surfel_data> b_SurfelsData;
[[vk::binding(SURFEL_GRID_BINDING, 0)]] StructuredBuffer<uint> b_SurfelsGrid;
[[vk::binding(SURFEL_GRID_HASH_BINDING, 0)]] StructuredBuffer<uint> b_SurfelsGridHashMap;
[[vk::binding(SURFEL_GRID_DATA_BINDING, 0)]] StructuredBuffer<uint> b_SurfelsGridData;
[[vk::binding(SURFEL_LIGHTING_DATA_IN_BINDING, 0)]] StructuredBuffer<surfel_lighting_data> b_InSurfelsLighting;
[[vk::binding(SURFEL_LAST_USAGE_BINDING, 0)]] RWStructuredBuffer<uint> b_SurfelsLastUsage;

void shade_pixel<let UseSurfelsGI : bool>(uint3 groupId, uint groupIndex)
{
    const uint2 localGroupId = quad_remap_lane_8x8(groupIndex);
    const uint2 screenPos = groupId.xy * 8u + localGroupId;

    uint2 resolution;
    t_InGBuffer0.GetDimensions(resolution.x, resolution.y);

    if (screenPos.x >= resolution.x || screenPos.y >= resolution.y)
    {
        return;
    }

    gbuffer0 g0;
    gbuffer_unpack(g0, t_InGBuffer0[screenPos]);

    if (g0.roughness < 0.0f)
    {
        const float2 ndc = screen_to_ndc(screenPos, resolution);
        ray cameraRay;
        cameraRay.origin = b_CameraBuffer.position;
        cameraRay.direction = camera_ray_direction(b_CameraBuffer, ndc);

        const float4 skybox = skybox_sample_screenspace(
            b_SkyboxSettings.g_SkyboxTexture,
            b_SkyboxSettings.g_SkyboxMultiplier,
            cameraRay,
            screenPos,
            resolution);

        t_OutShadedImage[screenPos] = skybox;
        return;
    }

    gbuffer1 g1;
    gbuffer2 g2;
    gbuffer3 g3;

    gbuffer_unpack(g1, t_InGBuffer1[screenPos]);
    gbuffer_unpack(g2, t_InGBuffer2[screenPos]);
    gbuffer_unpack(g3, t_InGBuffer3[screenPos]);

    pbr_material pbr;
    pbr.albedo = g2.albedo;
    pbr.metalness = g2.metalness;
    pbr.roughness = g0.roughness;
    pbr.ior = g3.ior;
    pbr.emissive = g3.emissive;

    float3 reflected = float3(0.0f, 0.0f, 0.0f);
    const float3 viewWS = normalize(b_CameraBuffer.position - g0.position);
    const float2 screenUV = (float2(screenPos) + 0.5f) / float2(resolution);

    for (uint lightIndex = 0u; lightIndex < b_LightConfig.lightsCount; ++lightIndex)
    {
        float visibility = 1.0f;
        const uint visibilityMap = b_ShadowMaps[lightIndex];

        if (visibilityMap != 0u)
        {
            visibility = texture_sample_2d_lod(visibilityMap, sampler_id.nearest, screenUV, 0.0f).r;
        }

        float3 L;
        const float3 contribution = light_contribution(b_LightData[lightIndex], g0.position, L);
        const float3 brdf = pbr_brdf(g1.normal, viewWS, L, pbr);

        reflected += visibility * contribution * brdf;
    }

    if (UseSurfelsGI)
    {
        const float ao = t_InAmbientOcclusion.SampleLevel(g_Samplers[uint(sampler_id.linear_repeat)], screenUV, 0.0f).r;
        const float3 giContribution = surfel_calculate_contribution(
            g0.position,
            g1.normal,
            0u,
            b_SurfelsData,
            b_SurfelsGrid,
            b_SurfelsGridHashMap,
            b_SurfelsGridData,
            b_InSurfelsLighting,
            b_SurfelsLastUsage);
        reflected += ao * giContribution * pbr_brdf(g1.normal, viewWS, g1.normal, pbr);
    }

    t_OutShadedImage[screenPos] = float4(reflected, 1.0f);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void main_direct(uint3 groupId : SV_GroupID, uint groupIndex : SV_GroupIndex)
{
    shade_pixel<false>(groupId, groupIndex);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void main_surfels_gi(uint3 groupId : SV_GroupID, uint groupIndex : SV_GroupIndex)
{
    shade_pixel<true>(groupId, groupIndex);
}
