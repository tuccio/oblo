import fog.fog_common;
import renderer.camera;
import renderer.textures;

[[vk::binding(0, 0)]]
ConstantBuffer<camera_buffer> b_CameraBuffer;
[[vk::binding(1, 0)]]
ConstantBuffer<fog_settings> b_FogSettings;
[[vk::binding(2, 0)]]
Texture3D<float4> t_InScatteringVolume;
[[vk::binding(3, 0), vk::image_format("rgba16f")]]
RWTexture3D<float4> t_OutIntegratedVolume;

[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    const uint3 gridSize = b_FogSettings.gridSize;
    const uint2 xy = dispatchThreadId.xy;
    if (xy.x >= gridSize.x || xy.y >= gridSize.y)
    {
        return;
    }

    const float nearPlane = fog_near_plane(b_CameraBuffer);
    const float farPlane = fog_far_plane(b_CameraBuffer, b_FogSettings);

    const float2 uv = (float2(xy) + 0.5f) / float2(gridSize.xy);
    const float2 ndc = uv * 2.0f - 1.0f;
    const float3 rayDirWS = camera_ray_direction(b_CameraBuffer, ndc);
    const float invViewZCos = 1.0f / fog_view_z_cos(b_CameraBuffer, rayDirWS);

    float3 accumScattering = float3(0.0f);
    float accumTransmittance = 1.0f;
    float prevViewDepth = nearPlane;

    for (uint z = 0u; z < gridSize.z; ++z)
    {
        const float nextZNorm = float(z + 1u) / float(gridSize.z);
        const float nextViewDepth = fog_slice_to_linear_depth(nextZNorm, nearPlane, farPlane);
        const float stepLength = max(nextViewDepth - prevViewDepth, 0.0f) * invViewZCos;
        prevViewDepth = nextViewDepth;

        // Single-slice XY filter (no Z blur, so bright far fog never bleeds forward onto foreground geometry)
        const float3 uvw = float3(uv, (float(z) + 0.5f) / float(gridSize.z));
        const float2 r = (1.0f / float2(gridSize.xy)) * 0.5f;
        const SamplerState linearClamp = g_Samplers[uint(sampler_id.linear_clamp_edge)];

        float4 sampleData = t_InScatteringVolume.SampleLevel(linearClamp, uvw, 0.0f) * 2.0f;
        sampleData += t_InScatteringVolume.SampleLevel(linearClamp, uvw + float3(-r.x, -r.y, 0.0f), 0.0f);
        sampleData += t_InScatteringVolume.SampleLevel(linearClamp, uvw + float3( r.x, -r.y, 0.0f), 0.0f);
        sampleData += t_InScatteringVolume.SampleLevel(linearClamp, uvw + float3(-r.x,  r.y, 0.0f), 0.0f);
        sampleData += t_InScatteringVolume.SampleLevel(linearClamp, uvw + float3( r.x,  r.y, 0.0f), 0.0f);
        sampleData *= (1.0f / 6.0f);
        const bool sampleValid = !any(isnan(sampleData)) && !any(isinf(sampleData));
        const float3 inScattering = sampleValid ? clamp(sampleData.rgb, float3(0.0f), float3(64.0f)) : float3(0.0f);
        const float extinction = sampleValid ? clamp(sampleData.a, 0.0f, 64.0f) : 0.0f;

        // Energy-conserving analytical slice integration (Hillaire 2015)
        const float sliceTransmittance = exp(-extinction * stepLength);
        const float3 sint = extinction > 1e-6f
            ? (inScattering - inScattering * sliceTransmittance) / extinction
            : inScattering * stepLength;

        accumScattering = clamp(accumScattering + accumTransmittance * sint, float3(0.0f), float3(64.0f));
        accumTransmittance *= sliceTransmittance;

        t_OutIntegratedVolume[uint3(xy, z)] = float4(accumScattering, saturate(accumTransmittance));
    }
}
