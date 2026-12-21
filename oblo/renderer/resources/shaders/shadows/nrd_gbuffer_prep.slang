#include "deferred/gbuffer.slang"
#include "renderer/camera.slang"
#include "renderer/nrd/nrd.slang"

[[vk::binding(0, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> t_InGBuffer0;
[[vk::binding(1, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> t_InGBuffer1;
[[vk::binding(2, 0)]] [[vk::image_format("r32f")]] RWTexture2D<float> t_OutViewZ;
[[vk::binding(3, 0)]] [[vk::image_format("rgb10_a2")]] RWTexture2D<float4> t_OutNormalRoughness;

[[vk::binding(16, 0)]] ConstantBuffer<camera_buffer> b_CameraBuffer;

[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    uint2 resolution;
    t_InGBuffer0.GetDimensions(resolution.x, resolution.y);

    const uint2 screenPos = dispatchThreadId.xy;

    if (screenPos.x >= resolution.x || screenPos.y >= resolution.y)
    {
        return;
    }

    gbuffer0 g0;
    gbuffer_unpack(g0, t_InGBuffer0[screenPos]);

    if (g0.roughness < 0.0f)
    {
        t_OutViewZ[screenPos] = -NRD_FP16_MAX;
        t_OutNormalRoughness[screenPos] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }

    gbuffer1 g1;
    gbuffer_unpack(g1, t_InGBuffer1[screenPos]);

    const float3 normalWS = normalize(g1.normal);
    const float4 positionVS = mul(b_CameraBuffer.view, float4(g0.position, 1.0f));
    const float viewZ = positionVS.z;

    const float4 normalAndRoughness =
        NRD_FrontEnd_PackNormalAndRoughness(normalWS, g0.roughness, NRD_MATERIAL_ID_PBR_OPAQUE);

    t_OutViewZ[screenPos] = viewZ;
    t_OutNormalRoughness[screenPos] = normalAndRoughness;
}
