import fog.fog_common;
import renderer.camera;
import renderer.constants;
import renderer.lights;
import renderer.textures;
import skybox.skybox_utility;

#if USE_SURFEL_GI
import renderer.utility.hash_map;
import surfels.contribution;
import surfels.surfel_data;
#endif

struct skybox_settings
{
    float3 g_SkyboxMultiplier;
    uint g_SkyboxTexture;
};

struct time_buffer
{
    uint frameIndex;
    uint3 _padding;
};

struct fog_inject_params
{
    uint historyValid;
    float historyWeight;
    uint2 _padding;
};

[[vk::binding(0, 0)]]
ConstantBuffer<camera_buffer> b_CameraBuffer;
[[vk::binding(1, 0)]]
ConstantBuffer<time_buffer> b_TimeBuffer;
[[vk::binding(2, 0)]]
ConstantBuffer<fog_settings> b_FogSettings;
[[vk::binding(3, 0)]]
ConstantBuffer<light_config> b_LightConfig;
[[vk::binding(4, 0)]]
StructuredBuffer<light_data> b_LightData;
[[vk::binding(5, 0)]]
ConstantBuffer<skybox_settings> b_SkyboxSettings;
[[vk::binding(6, 0)]]
RaytracingAccelerationStructure u_SceneTLAS;
[[vk::binding(7, 0), vk::image_format("rgba16f")]]
RWTexture3D<float4> t_OutScatteringVolume;
[[vk::binding(8, 0)]]
ConstantBuffer<fog_inject_params> b_FogInjectParams;
[[vk::binding(9, 0)]]
Texture2D<float> t_InDepthBuffer;
[[vk::binding(10, 0)]]
Texture3D<float4> t_InHistoryScatteringVolume;
[[vk::binding(11, 0)]]
StructuredBuffer<fog_volume_data> b_FogVolumes;

#if USE_SURFEL_GI
[[vk::binding(SURFEL_DATA_BINDING, 0)]]
StructuredBuffer<surfel_data> b_SurfelsData;
[[vk::binding(SURFEL_GRID_BINDING, 0)]]
StructuredBuffer<surfel_grid_cell> b_SurfelsGrid;
[[vk::binding(SURFEL_GRID_HEADER_BINDING, 0)]]
StructuredBuffer<surfel_grid_header> b_SurfelsGridHeader;
[[vk::binding(SURFEL_GRID_HASH_BINDING, 0)]]
StructuredBuffer<hash_map_entry> b_SurfelsGridHashMap;
[[vk::binding(SURFEL_GRID_DATA_BINDING, 0)]]
StructuredBuffer<uint> b_SurfelsGridData;
[[vk::binding(SURFEL_LIGHTING_DATA_IN_BINDING, 0)]]
StructuredBuffer<surfel_lighting_data> b_InSurfelsLighting;
[[vk::binding(SURFEL_LAST_USAGE_BINDING, 0)]]
RWStructuredBuffer<uint> b_SurfelsLastUsage;
#endif

float3 sample_skybox_ambient(float3 dir)
{
    if (b_SkyboxSettings.g_SkyboxTexture == 0u)
    {
        return float3(0.0f);
    }

    const float2 uv = skybox_uv_from_ray_direction(dir);
    return texture_sample_2d_lod(b_SkyboxSettings.g_SkyboxTexture, sampler_id.linear_repeat, uv, 0.0f).xyz *
        b_SkyboxSettings.g_SkyboxMultiplier;
}

bool trace_volumetric_shadow_ray(float3 origin, float3 L, float tMax)
{
    RayDesc shadowRay;
    shadowRay.Origin = origin;
    shadowRay.Direction = L;
    shadowRay.TMin = 0.01f;
    shadowRay.TMax = tMax;

    RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_SKIP_CLOSEST_HIT_SHADER>
        shadowQuery;
    shadowQuery.TraceRayInline(u_SceneTLAS, RAY_FLAG_NONE, 0xff, shadowRay);
    shadowQuery.Proceed();

    return shadowQuery.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
}

bool is_froxel_occluded(uint3 froxelId, float3 gridSizeF, float nearPlane, float farPlane)
{
    uint2 depthRes;
    t_InDepthBuffer.GetDimensions(depthRes.x, depthRes.y);
    if (depthRes.x == 0u || depthRes.y == 0u)
    {
        return false;
    }

    const int2 maxCoord = int2(depthRes) - int2(1, 1);
    const float2 uvMin = float2(froxelId.xy) / gridSizeF.xy;
    const float2 uvMax = float2(froxelId.xy + 1u) / gridSizeF.xy;
    const float2 uvCenter = (uvMin + uvMax) * 0.5f;

    const float2 sampleUVs[5] = {
        uvCenter,
        uvMin,
        float2(uvMax.x, uvMin.y),
        float2(uvMin.x, uvMax.y),
        uvMax,
    };

    // Reverse-Z: 0.0 is far plane / no-hit, 1.0 is near plane.
    // Find the farthest opaque depth in the froxel XY footprint.
    float minDepth = 1.0f;
    for (uint i = 0u; i < 5u; ++i)
    {
        const int2 px = clamp(int2(sampleUVs[i] * float2(depthRes)), int2(0, 0), maxCoord);
        const float d = t_InDepthBuffer.Load(int3(px, 0));
        if (camera_depth_no_hit(d))
        {
            return false;
        }
        minDepth = min(minDepth, d);
    }

    const float2 centerNDC = uvCenter * 2.0f - 1.0f;
    const float3 opaqueWS = camera_unproject_world_space(b_CameraBuffer, centerNDC, minDepth);
    const float maxOpaqueViewDepth = fog_view_depth(b_CameraBuffer, opaqueWS);

    // Pad by 2 slices so integrate's XY filter and foreground silhouettes never read a culled froxel.
    const float safeSliceZ = max(float(froxelId.z) - 2.0f, 0.0f) / gridSizeF.z;
    const float froxelMinViewDepth = fog_slice_to_linear_depth(safeSliceZ, nearPlane, farPlane);
    return froxelMinViewDepth > maxOpaqueViewDepth;
}

[shader("compute")]
[numthreads(4, 4, 4)]
void main(uint3 dispatchThreadId: SV_DispatchThreadID)
{
    if (any(dispatchThreadId >= b_FogSettings.gridSize))
    {
        return;
    }

    if ((b_FogSettings.extinction <= 0.0f && b_FogSettings.volumeCount == 0u) || b_FogSettings.maxDistance <= 0.0f)
    {
        t_OutScatteringVolume[dispatchThreadId] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }

    const float nearPlane = fog_near_plane(b_CameraBuffer);
    const float farPlane = fog_far_plane(b_CameraBuffer, b_FogSettings);
    const float3 gridSizeF = float3(b_FogSettings.gridSize);

    if (is_froxel_occluded(dispatchThreadId, gridSizeF, nearPlane, farPlane))
    {
        t_OutScatteringVolume[dispatchThreadId] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }

    // Per-froxel R3 low-discrepancy jitter (plastic constant phi_3 ~= 1.2207440846)
    // with a spatial Cranley-Patterson offset so the whole volume does not wobble in unison.
    const float t = float(b_TimeBuffer.frameIndex & 1023u);
    const float3 r3 = float3(0.8191725134f, 0.6710436067f, 0.5497004779f);
    const float3 spatialOffset = float3(
        fog_interleaved_gradient_noise(float2(dispatchThreadId.xy) + float(dispatchThreadId.z) * 1.6180339f, 0u),
        fog_interleaved_gradient_noise(float2(dispatchThreadId.yz) + float(dispatchThreadId.x) * 2.4142135f, 1u),
        fog_interleaved_gradient_noise(float2(dispatchThreadId.zx) + float(dispatchThreadId.y) * 1.7320508f, 2u));
    const float3 jitter = frac(spatialOffset + r3 * t);
    const float3 sampleUVW = (float3(dispatchThreadId) + jitter) / gridSizeF;

    float3 rayDirWS;
    const float3 samplePosWS = fog_froxel_to_world_pos(sampleUVW, b_CameraBuffer, nearPlane, farPlane, rayDirWS);

    const float heightDensity = fog_evaluate_height_density(b_FogSettings, samplePosWS.y);
    float extinction = max(b_FogSettings.extinction, 0.0f) * heightDensity;
    float3 scattering = max(b_FogSettings.scattering, float3(0.0f)) * heightDensity;

    // Accumulate local fog volumes
    for (uint v = 0u; v < b_FogSettings.volumeCount; ++v)
    {
        const fog_volume_data vol = b_FogVolumes[v];
        const float w = fog_volume_weight(vol, samplePosWS);
        if (w <= 0.0f)
        {
            continue;
        }

        extinction += max(vol.extinction, 0.0f) * w;
        scattering += max(vol.scattering, float3(0.0f)) * w;
    }

    if (extinction <= 1e-6f)
    {
        t_OutScatteringVolume[dispatchThreadId] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }

    float3 radiance = float3(0.0f);

    // Direct lights with inline RT shadows (1 ray per froxel per frame, temporally accumulated)
    for (uint lightIndex = 0u; lightIndex < b_LightConfig.lightsCount; ++lightIndex)
    {
        const light_data light = b_LightData[lightIndex];
        float3 L;
        const float3 contribution = light_contribution(light, samplePosWS, L);
        if (max(max(contribution.x, contribution.y), contribution.z) <= 0.0f)
        {
            continue;
        }

#if USE_SHADOWS
        if ((light.flags & uint(light_flags.shadow_caster)) != 0u)
        {
            float tMax = 1e6f;
            if (light.type != uint(light_type.directional))
            {
                tMax = max(length(light.position - samplePosWS) - 0.05f, 0.01f);
            }

            if (trace_volumetric_shadow_ray(samplePosWS, L, tMax))
            {
                continue;
            }
        }
#endif

        const float cosTheta = dot(L, rayDirWS);
        const float phase = fog_henyey_greenstein(cosTheta, b_FogSettings.anisotropy);
        radiance += contribution * phase;
    }

    // Approximate isotropic ambient in-scattering from Surfels GI when possible.
    // Fallback to skybox otherwise.
    float3 ambient = sample_skybox_ambient(float3(0.0f, 1.0f, 0.0f));

#if USE_SURFEL_GI
    const float3 giIrradiance = surfel_calculate_contribution(samplePosWS,
        float3(0.0f, 1.0f, 0.0f),
        SURFEL_SECONDARY_USAGE_PRIORITY_PENALTY,
        b_SurfelsData,
        b_SurfelsGrid,
        b_SurfelsGridHeader,
        b_SurfelsGridHashMap,
        b_SurfelsGridData,
        b_InSurfelsLighting,
        b_SurfelsLastUsage,
        false);

    if (max(giIrradiance.x, max(giIrradiance.y, giIrradiance.z)) > 1e-5f)
    {
        ambient = giIrradiance;
    }
#endif

    radiance += ambient * (0.25f * FLOAT_INV_PI);

    // Sanitize and clamp scattering radiance so NaN/Inf/garbage never poisons the volume
    if (any(isnan(radiance)) || any(isinf(radiance)))
    {
        radiance = float3(0.0f);
    }
    radiance = clamp(radiance, float3(0.0f), float3(64.0f));

    float4 currentValue = float4(radiance * scattering, max(extinction, 0.0f));

    // Temporal reprojection using un-jittered froxel center
    if (b_FogInjectParams.historyValid != 0u && b_FogInjectParams.historyWeight > 0.0f)
    {
        const float3 centerUVW = (float3(dispatchThreadId) + 0.5f) / gridSizeF;
        float3 centerRayDirWS;
        const float3 centerPosWS =
            fog_froxel_to_world_pos(centerUVW, b_CameraBuffer, nearPlane, farPlane, centerRayDirWS);

        float3 prevUVW;
        if (fog_world_pos_to_prev_uvw(centerPosWS, b_CameraBuffer, nearPlane, farPlane, prevUVW))
        {
            const float4 history =
                t_InHistoryScatteringVolume.SampleLevel(g_Samplers[uint(sampler_id.linear_clamp_edge)], prevUVW, 0.0f);

            if (!any(isnan(history)) && !any(isinf(history)))
            {
                const float4 safeHistory =
                    float4(clamp(history.rgb, float3(0.0f), float3(64.0f)), clamp(history.a, 0.0f, 64.0f));
                currentValue = lerp(currentValue, safeHistory, saturate(b_FogInjectParams.historyWeight));
            }
        }
    }

    t_OutScatteringVolume[dispatchThreadId] = currentValue;
}
