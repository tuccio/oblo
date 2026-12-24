import renderer.nrd.nrd;

[[vk::binding(0, 0), vk::image_format("rgba16f")]]
RWTexture2D<float4> t_InDenoisedRadiance;
[[vk::binding(1, 0), vk::image_format("rgba16f")]]
RWTexture2D<float4> t_OutSurfelGI;

[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 dispatchThreadId: SV_DispatchThreadID)
{
    uint2 resolution;
    t_OutSurfelGI.GetDimensions(resolution.x, resolution.y);

    const uint2 pos = dispatchThreadId.xy;

    if (pos.x >= resolution.x || pos.y >= resolution.y)
    {
        return;
    }

    const float4 denoised = nrd_reblur_unpack_radiance_and_norm_hit_dist(t_InDenoisedRadiance[pos]);
    t_OutSurfelGI[pos] = float4(max(float3(0.0f), denoised.rgb), 1.0f);
}
