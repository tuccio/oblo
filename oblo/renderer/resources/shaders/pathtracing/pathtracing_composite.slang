import renderer.nrd.nrd;

[[vk::binding(0, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> t_InDenoisedRadiance;
[[vk::binding(1, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> t_InAlbedo;
[[vk::binding(2, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> t_InEmissive;
[[vk::binding(3, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> t_OutShadedImage;

[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    uint2 resolution;
    t_OutShadedImage.GetDimensions(resolution.x, resolution.y);

    const uint2 screenPos = dispatchThreadId.xy;

    if (screenPos.x >= resolution.x || screenPos.y >= resolution.y)
    {
        return;
    }

    const float4 denoised = nrd_reblur_unpack_radiance_and_norm_hit_dist(t_InDenoisedRadiance[screenPos]);
    const float3 albedo = t_InAlbedo[screenPos].rgb;
    const float3 emissive = t_InEmissive[screenPos].rgb;

    t_OutShadedImage[screenPos] = float4(denoised.rgb * albedo + emissive, 1.0f);
}
