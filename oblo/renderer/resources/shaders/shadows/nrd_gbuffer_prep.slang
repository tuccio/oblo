import renderer.camera;
import renderer.nrd.nrd;

[[vk::binding(0, 0)]]
Texture2D<float> t_InDepthBuffer;
[[vk::binding(1, 0), vk::image_format("rgb10_a2")]]
RWTexture2D<float4> t_InGBuffer1;
[[vk::binding(2, 0), vk::image_format("r32f")]]
RWTexture2D<float> t_OutViewZ;
[[vk::binding(3, 0), vk::image_format("rgb10_a2")]]
RWTexture2D<float4> t_OutNormalRoughness;

#if HALF_RES != 0
[[vk::binding(4, 0), vk::image_format("r32f")]]
RWTexture2D<float> t_OutHalfViewZ;
[[vk::binding(5, 0), vk::image_format("rgb10_a2")]]
RWTexture2D<float4> t_OutHalfNormalRoughness;
#endif

[[vk::binding(16, 0)]]
ConstantBuffer<camera_buffer> b_CameraBuffer;

struct push_constants
{
    uint frameIndex;
};

[[vk::push_constant]]
push_constants c_PushConstants;

void write_outputs(uint2 screenPos, uint2 resolution, float viewZ, float4 normalAndRoughness)
{
    t_OutViewZ[screenPos] = viewZ;
    t_OutNormalRoughness[screenPos] = normalAndRoughness;

#if HALF_RES != 0
    const uint2 jitterOffset = uint2(c_PushConstants.frameIndex & 1u, (c_PushConstants.frameIndex >> 1u) & 1u);
    const uint2 halfPos = screenPos >> 1u;
    const uint2 targetPos = min(halfPos * 2u + jitterOffset, resolution - 1u);
    if (all(screenPos == targetPos))
    {
        t_OutHalfViewZ[halfPos] = viewZ;
        t_OutHalfNormalRoughness[halfPos] = normalAndRoughness;
    }
#endif
}

[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 dispatchThreadId: SV_DispatchThreadID)
{
    uint2 resolution;
    t_InDepthBuffer.GetDimensions(resolution.x, resolution.y);

    const uint2 screenPos = dispatchThreadId.xy;

    if (screenPos.x >= resolution.x || screenPos.y >= resolution.y)
    {
        return;
    }

    float3 positionWS;
    if (!camera_reconstruct_world_position(b_CameraBuffer, t_InDepthBuffer, screenPos, resolution, positionWS))
    {
        write_outputs(screenPos, resolution, -NRD_FP16_MAX_VALUE, float4(0.0f, 0.0f, 0.0f, 0.0f));
        return;
    }
    const float4 positionVS = mul(b_CameraBuffer.view, float4(positionWS, 1.0f));
    const float viewZ = positionVS.z;

    const float4 normalAndRoughness = t_InGBuffer1[screenPos];

    write_outputs(screenPos, resolution, viewZ, normalAndRoughness);
}
