import fog.fog_common;
import renderer.camera;
import renderer.textures;

[[vk::binding(0, 0)]]
ConstantBuffer<camera_buffer> b_CameraBuffer;
[[vk::binding(1, 0)]]
ConstantBuffer<fog_settings> b_FogSettings;
[[vk::binding(2, 0)]]
Texture2D<float> t_InDepthBuffer;
[[vk::binding(3, 0)]]
Texture3D<float4> t_InIntegratedVolume;
[[vk::binding(4, 0), vk::image_format("rgba16f")]]
RWTexture2D<float4> t_InOutShadedImage;

[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    uint2 resolution;
    t_InOutShadedImage.GetDimensions(resolution.x, resolution.y);

    const uint2 screenPos = dispatchThreadId.xy;
    if (screenPos.x >= resolution.x || screenPos.y >= resolution.y)
    {
        return;
    }

    if ((b_FogSettings.extinction <= 0.0f && b_FogSettings.volumeCount == 0u) || b_FogSettings.maxDistance <= 0.0f)
    {
        return;
    }

    const float nearPlane = fog_near_plane(b_CameraBuffer);
    const float farPlane = fog_far_plane(b_CameraBuffer, b_FogSettings);

    const float depth = t_InDepthBuffer.Load(int3(screenPos, 0));
    const float2 uv = (float2(screenPos) + 0.5f) / float2(resolution);

    float viewDepth = farPlane;
    if (!camera_depth_no_hit(depth))
    {
        const float3 worldPos = camera_unproject_world_space(b_CameraBuffer, screenPos, resolution, depth);
        viewDepth = fog_view_depth(b_CameraBuffer, worldPos);
    }

    const float sliceZ = fog_linear_depth_to_slice(viewDepth, nearPlane, farPlane);
    float4 fog = t_InIntegratedVolume.SampleLevel(
        g_Samplers[uint(sampler_id.linear_clamp_edge)], float3(uv, sliceZ), 0.0f);
    if (any(isnan(fog)) || any(isinf(fog)))
    {
        fog = float4(0.0f, 0.0f, 0.0f, 1.0f);
    }
    fog.rgb = clamp(fog.rgb, float3(0.0f), float3(64.0f));
    fog.a = saturate(fog.a);

    const float4 sceneColor = t_InOutShadedImage[screenPos];
    const float3 safeScene = any(isnan(sceneColor.rgb)) || any(isinf(sceneColor.rgb))
        ? float3(0.0f)
        : clamp(sceneColor.rgb, float3(0.0f), float3(64.0f));
    t_InOutShadedImage[screenPos] = float4(safeScene * fog.a + fog.rgb, sceneColor.a);
}
