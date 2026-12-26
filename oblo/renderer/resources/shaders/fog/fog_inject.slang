import fog.fog_common;
import renderer.camera;
import renderer.constants;
import renderer.lights;
import renderer.textures;
import skybox.skybox_utility;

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

[shader("compute")]
[numthreads(4, 4, 4)]
void main(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    if (any(dispatchThreadId >= b_FogSettings.gridSize))
    {
        return;
    }

    if (b_FogSettings.extinction <= 0.0f || b_FogSettings.maxDistance <= 0.0f)
    {
        t_OutScatteringVolume[dispatchThreadId] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }

    const float nearPlane = fog_near_plane(b_CameraBuffer);
    const float farPlane = fog_far_plane(b_CameraBuffer, b_FogSettings);

    const float3 gridSizeF = float3(b_FogSettings.gridSize);

    // 4-tap stratified 3D sampling pattern spread across X, Y, and Z to anti-alias
    // hard RT shadow boundaries without spatial checkerboard or temporal flicker
    const uint kSampleCount = 4u;
    const float3 kOffsets[4] = {
        float3(0.25f, 0.375f, 0.125f),
        float3(0.75f, 0.125f, 0.375f),
        float3(0.125f, 0.75f, 0.625f),
        float3(0.625f, 0.875f, 0.875f),
    };

    float3 totalRadiance = float3(0.0f);
    float totalHeightDensity = 0.0f;

    for (uint s = 0u; s < kSampleCount; ++s)
    {
        const float3 sampleUVW = (float3(dispatchThreadId) + kOffsets[s]) / gridSizeF;
        float3 rayDirWS;
        const float3 samplePosWS = fog_froxel_to_world_pos(sampleUVW, b_CameraBuffer, nearPlane, farPlane, rayDirWS);

        const float hd = fog_evaluate_height_density(b_FogSettings, samplePosWS.y);
        totalHeightDensity += hd;

        if (b_FogSettings.extinction * hd <= 1e-6f)
        {
            continue;
        }

        float3 sampleRadiance = float3(0.0f);

        // Direct lights with inline RT shadows
        for (uint lightIndex = 0u; lightIndex < b_LightConfig.lightsCount; ++lightIndex)
        {
            const light_data light = b_LightData[lightIndex];
            float3 L;
            const float3 contribution = light_contribution(light, samplePosWS, L);
            if (max(max(contribution.x, contribution.y), contribution.z) <= 0.0f)
            {
                continue;
            }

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

            const float cosTheta = dot(L, rayDirWS);
            const float phase = fog_henyey_greenstein(cosTheta, b_FogSettings.anisotropy);
            sampleRadiance += contribution * phase;
        }

        // Approximate isotropic ambient in-scattering from skybox
        const float3 skyAmbient = sample_skybox_ambient(float3(0.0f, 1.0f, 0.0f));
        sampleRadiance += skyAmbient * (0.25f * FLOAT_INV_PI);

        totalRadiance += sampleRadiance * hd;
    }

    const float invSampleCount = 1.0f / float(kSampleCount);
    const float heightDensity = totalHeightDensity * invSampleCount;
    const float3 scattering = b_FogSettings.scattering;
    const float extinction = b_FogSettings.extinction * heightDensity;
    totalRadiance *= invSampleCount;

    // Sanitize and clamp scattering radiance so NaN/Inf/garbage never poisons the volume
    if (any(isnan(totalRadiance)) || any(isinf(totalRadiance)))
    {
        totalRadiance = float3(0.0f);
    }
    totalRadiance = clamp(totalRadiance, float3(0.0f), float3(64.0f));

    float4 currentValue = float4(totalRadiance * max(scattering, float3(0.0f)), max(extinction, 0.0f));

    t_OutScatteringVolume[dispatchThreadId] = currentValue;
}
