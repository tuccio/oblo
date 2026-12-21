import deferred.gbuffer;
import renderer.camera;
import renderer.geometry.ray;
import renderer.lights;
import renderer.quad;
import renderer.shading.pbr;
import renderer.textures;
import skybox.skybox_sample;

#ifdef SURFELS_GI
import renderer.utility.hash_map;
import surfels.surfel_data;
#endif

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

#ifdef SURFELS_GI
[[vk::binding(5, 0)]] Texture2D<float4> t_InAmbientOcclusion;

[[vk::binding(SURFEL_DATA_BINDING, 0)]] StructuredBuffer<surfel_data> b_SurfelsData;
[[vk::binding(SURFEL_GRID_BINDING, 0)]] StructuredBuffer<uint> b_SurfelsGrid;
[[vk::binding(SURFEL_GRID_HASH_BINDING, 0)]] StructuredBuffer<uint> b_SurfelsGridHashMap;
[[vk::binding(SURFEL_GRID_DATA_BINDING, 0)]] StructuredBuffer<uint> b_SurfelsGridData;
[[vk::binding(SURFEL_LIGHTING_DATA_IN_BINDING, 0)]] StructuredBuffer<surfel_lighting_data> b_InSurfelsLighting;
[[vk::binding(SURFEL_LAST_USAGE_BINDING, 0)]] RWStructuredBuffer<uint> b_SurfelsLastUsage;

bool find_grid_entry(surfel_grid_header header, uint hashMask, int3 cell, out uint outIndex)
{
    const uint hash = surfel_grid_cell_hash(header, cell);

    for (uint i = 0u; i < SURFEL_HASH_MAX_PROBES; ++i)
    {
        const uint cellIndex = hash_map_index_probe(hash, i, hashMask);
        const hash_map_entry entry = surfel_hash_entry_load(b_SurfelsGridHashMap, cellIndex);

        bool keepSearching;
        if (hash_map_try_find(entry, hash, keepSearching))
        {
            outIndex = cellIndex;
            return true;
        }

        if (!keepSearching)
        {
            break;
        }
    }

    outIndex = 0u;
    return false;
}

float3 surfel_calculate_contribution(float3 position, float3 normal)
{
    float3 irradiance = float3(0.0f);
    float weightSum = 0.0f;

    const surfel_grid_header header = surfel_grid_header_load(b_SurfelsGrid);
    const int3 cell = surfel_grid_find_cell(header, position);

    if (surfel_grid_has_cell(header, cell))
    {
        const uint hashMask = b_SurfelsGridHashMap[0u];
        uint cellIndex;

        if (!find_grid_entry(header, hashMask, cell, cellIndex))
        {
            return irradiance;
        }

        float3 allSum = float3(0.0f);
        float allWeightSum = 0.0f;

        const surfel_grid_cell gridCell = surfel_grid_cell_load(b_SurfelsGrid, cellIndex);

        for (surfel_grid_cell_iterator it = surfel_grid_cell_iterator_begin(gridCell);
             surfel_grid_cell_iterator_has_next(it);
             surfel_grid_cell_iterator_advance(it))
        {
            const uint surfelId = b_SurfelsGridData[surfel_grid_data_word(it.index)];
            const surfel_data surfel = b_SurfelsData[surfelId];
            const surfel_lighting_data surfelLight = b_InSurfelsLighting[surfelId];

            const float3 pToS = surfel.positionWS - position;
            const float distance2 = dot(pToS, pToS);
            const float maxInfluenceDistance2 = max(1e-6f, SURFEL_SHARING_SCALE2 * surfel.radius * surfel.radius);

            const float angleWeight = max(dot(surfel.normalWS, normal), 0.0f);
            const float distanceWeight = max(0.0f, 1.0f - distance2 / maxInfluenceDistance2);
            const float samplesWeight = smoothstep(0.0f, 1.0f, min(float(surfelLight.numSamples) / 32.0f, 1.0f));
            const float weight = angleWeight * distanceWeight * samplesWeight;

            weightSum += weight;
            irradiance += weight * surfelLight.irradiance;

            const float fallbackWeight = angleWeight * samplesWeight;
            allSum += fallbackWeight * surfelLight.irradiance;
            allWeightSum += fallbackWeight;

            if (distanceWeight > 1e-5f && angleWeight > 1e-5f &&
                b_SurfelsLastUsage[surfelId] < header.currentTimestamp)
            {
                uint unused;
                InterlockedMax(b_SurfelsLastUsage[surfelId], header.currentTimestamp, unused);
            }
        }

        const float3 weightedAvg = weightSum < 1e-1f ? float3(0.0f) : irradiance / weightSum;

        if (weightSum < 1.0f)
        {
            const float3 gridAvg = allWeightSum <= 0.0f ? float3(0.0f) : allSum / allWeightSum;
            irradiance = lerp(gridAvg, weightedAvg, weightSum);
        }
        else
        {
            irradiance = weightedAvg;
        }
    }

    return irradiance;
}
#endif

[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 groupId : SV_GroupID, uint groupIndex : SV_GroupIndex)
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
            visibility = texture_sample_2d_lod(visibilityMap, OBLO_SAMPLER_NEAREST, screenUV, 0.0f).r;
        }

        float3 L;
        const float3 contribution = light_contribution(b_LightData[lightIndex], g0.position, L);
        const float3 brdf = pbr_brdf(g1.normal, viewWS, L, pbr);

        reflected += visibility * contribution * brdf;
    }

#ifdef SURFELS_GI
    const float ao = t_InAmbientOcclusion.SampleLevel(g_Samplers[OBLO_SAMPLER_LINEAR_REPEAT], screenUV, 0.0f).r;
    const float3 giContribution = surfel_calculate_contribution(g0.position, g1.normal);
    reflected += ao * giContribution * pbr_brdf(g1.normal, viewWS, g1.normal, pbr);
#endif

    t_OutShadedImage[screenPos] = float4(reflected, 1.0f);
}
