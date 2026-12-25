import deferred.gbuffer;
import renderer.camera;
import renderer.instances;
import renderer.material;
import renderer.nrd.nrd;
import visibility.visibility_buffer;

#define NEED_VIEWZ (OUT_VIEWZ || OUT_HALF_VIEWZ)
#define NEED_NORMAL_ROUGHNESS (OUT_NORMAL_ROUGHNESS || OUT_HALF_NORMAL_ROUGHNESS)
#define NEED_HALF (OUT_HALF_VIEWZ || OUT_HALF_NORMAL_ROUGHNESS || OUT_HALF_MV)

#if NEED_VIEWZ
[[vk::binding(0, 0)]]
Texture2D<float> t_InDepthBuffer;
[[vk::binding(16, 0)]]
ConstantBuffer<camera_buffer> b_CameraBuffer;
#endif

#if NEED_NORMAL_ROUGHNESS
[[vk::binding(1, 0), vk::image_format("rgb10_a2")]]
RWTexture2D<float4> t_InGBuffer1;
[[vk::binding(8, 0), vk::image_format("rg32ui")]]
RWTexture2D<uint2> t_InVisibilityBuffer;
#endif

#if OUT_VIEWZ
[[vk::binding(2, 0), vk::image_format("r32f")]]
RWTexture2D<float> t_OutViewZ;
#endif

#if OUT_NORMAL_ROUGHNESS
[[vk::binding(3, 0), vk::image_format("rgb10_a2")]]
RWTexture2D<float4> t_OutNormalRoughness;
#endif

#if OUT_HALF_VIEWZ
[[vk::binding(4, 0), vk::image_format("r32f")]]
RWTexture2D<float> t_OutHalfViewZ;
#endif

#if OUT_HALF_NORMAL_ROUGHNESS
[[vk::binding(5, 0), vk::image_format("rgb10_a2")]]
RWTexture2D<float4> t_OutHalfNormalRoughness;
#endif

#if OUT_HALF_MV
[[vk::binding(6, 0)]]
Texture2D<float2> t_InMotionVectors;
[[vk::binding(7, 0), vk::image_format("rg16f")]]
RWTexture2D<float2> t_OutHalfMotionVectors;
#endif

#if NEED_HALF
struct push_constants
{
    uint frameIndex;
};

[[vk::push_constant]]
push_constants c_PushConstants;
#endif

[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 dispatchThreadId: SV_DispatchThreadID)
{
    uint2 resolution;
#if NEED_VIEWZ
    t_InDepthBuffer.GetDimensions(resolution.x, resolution.y);
#elif NEED_NORMAL_ROUGHNESS
    t_InGBuffer1.GetDimensions(resolution.x, resolution.y);
#else
    t_InMotionVectors.GetDimensions(resolution.x, resolution.y);
#endif

    const uint2 screenPos = dispatchThreadId.xy;

    if (screenPos.x >= resolution.x || screenPos.y >= resolution.y)
    {
        return;
    }

#if NEED_HALF
    const uint2 jitterOffset = uint2(c_PushConstants.frameIndex & 1u, (c_PushConstants.frameIndex >> 1u) & 1u);
    const uint2 halfPos = screenPos >> 1u;
    const uint2 targetPos = min(halfPos * 2u + jitterOffset, resolution - 1u);
    const bool isHalfSample = all(screenPos == targetPos);
#endif

#if NEED_VIEWZ
    float viewZ = -NRD_FP16_MAX_VALUE;
    bool hit = false;
    float3 positionWS;
    if (camera_reconstruct_world_position(b_CameraBuffer, t_InDepthBuffer, screenPos, resolution, positionWS))
    {
        const float4 positionVS = mul(b_CameraBuffer.view, float4(positionWS, 1.0f));
        viewZ = positionVS.z;
        hit = true;
    }

#if OUT_VIEWZ
    t_OutViewZ[screenPos] = viewZ;
#endif
#if OUT_HALF_VIEWZ
    if (isHalfSample)
    {
        t_OutHalfViewZ[halfPos] = viewZ;
    }
#endif
#endif

#if NEED_NORMAL_ROUGHNESS
    float4 normalAndRoughness = float4(0.0f, 0.0f, 0.0f, 0.0f);
    bool writeNR = true;
#if NEED_VIEWZ
    writeNR = hit;
#endif
    if (writeNR)
    {
        normalAndRoughness = t_InGBuffer1[screenPos];
        visibility_buffer_data vb;
        visibility_buffer_parse_instance_ids(t_InVisibilityBuffer[screenPos].x, vb);
        const gpu_material mat = get_instance_data(vb.instanceTableId, Materials, vb.instanceId);
        if (mat.coatWeight > 0.0f)
        {
            gbuffer1 g1;
            gbuffer_unpack(g1, normalAndRoughness);
            const float baseRoughness = clamp(g1.roughness, 0.02f, 1.0f);
            const float coatRoughness = clamp(mat.coatRoughness, 0.02f, 1.0f);
            g1.roughness = lerp(baseRoughness, min(baseRoughness, coatRoughness), mat.coatWeight);
            normalAndRoughness = gbuffer_pack(g1);
        }
    }

#if OUT_NORMAL_ROUGHNESS
    t_OutNormalRoughness[screenPos] = normalAndRoughness;
#endif
#if OUT_HALF_NORMAL_ROUGHNESS
    if (isHalfSample)
    {
        t_OutHalfNormalRoughness[halfPos] = normalAndRoughness;
    }
#endif
#endif

#if OUT_HALF_MV
    if (isHalfSample)
    {
        t_OutHalfMotionVectors[halfPos] = t_InMotionVectors.Load(int3(screenPos, 0));
    }
#endif
}
