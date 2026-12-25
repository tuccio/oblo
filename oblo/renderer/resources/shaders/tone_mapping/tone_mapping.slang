import renderer.color;
import renderer.config;
import tone_mapping.tonemap;

[[vk::binding(0, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> t_InHDR;
[[vk::binding(1, 0)]] [[vk::image_format("rgba8")]] RWTexture2D<float4> t_OutLDR;

struct push_constants
{
    float exposure;
};

[[vk::push_constant]]
push_constants c_PushConstants;

[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    uint2 resolution;
    t_InHDR.GetDimensions(resolution.x, resolution.y);

    const uint2 screenPos = dispatchThreadId.xy;

    if (screenPos.x >= resolution.x || screenPos.y >= resolution.y)
    {
        return;
    }

    const float4 hdr = t_InHDR[screenPos];
    const float3 exposed = hdr.xyz * c_PushConstants.exposure;
    const float4 ldr = float4(linear_to_srgb_float(tonemap_aces_hill(exposed)), hdr.w);

    t_OutLDR[screenPos] = ldr;
}
