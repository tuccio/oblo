import renderer.nrd.nrd;

[[vk::binding(0, 0)]]
[[vk::image_format("rgba16f")]]
RWTexture2D<float4> t_InDenoisedDiffRadiance;
[[vk::binding(1, 0)]]
[[vk::image_format("rgba16f")]]
RWTexture2D<float4> t_InAlbedo;
[[vk::binding(2, 0)]]
[[vk::image_format("rgba16f")]]
RWTexture2D<float4> t_InEmissive;
[[vk::binding(3, 0)]]
[[vk::image_format("rgba16f")]]
RWTexture2D<float4> t_OutShadedImage;
[[vk::binding(4, 0)]]
[[vk::image_format("rgba16f")]]
RWTexture2D<float4> t_InDenoisedSpecRadiance;

[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 dispatchThreadId: SV_DispatchThreadID)
{
    uint2 resolution;
    t_OutShadedImage.GetDimensions(resolution.x, resolution.y);

    const uint2 screenPos = dispatchThreadId.xy;

    if (screenPos.x >= resolution.x || screenPos.y >= resolution.y)
    {
        return;
    }

    const float4 albedoSample = t_InAlbedo[screenPos];
    const float3 emissive = t_InEmissive[screenPos].rgb;

    if (albedoSample.a <= 0.0f)
    {
        t_OutShadedImage[screenPos] = float4(emissive, 1.0f);
        return;
    }

    const float4 denoisedDiff = nrd_reblur_unpack_radiance_and_norm_hit_dist(t_InDenoisedDiffRadiance[screenPos]);
    const float4 denoisedSpec = nrd_reblur_unpack_radiance_and_norm_hit_dist(t_InDenoisedSpecRadiance[screenPos]);

    t_OutShadedImage[screenPos] = float4(denoisedDiff.rgb * albedoSample.rgb + denoisedSpec.rgb + emissive, 1.0f);
}
