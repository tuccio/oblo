import renderer.nrd.nrd;

[[vk::binding(0, 0), vk::image_format("rgba16f")]]
RWTexture2D<float4> t_InRawSurfelGI;
[[vk::binding(1, 0), vk::image_format("rgba16f")]]
RWTexture2D<float4> t_InDenoisedRadiance;
[[vk::binding(2, 0), vk::image_format("rgba16f")]]
RWTexture2D<float4> t_OutSurfelGI;

[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 dispatchThreadId: SV_DispatchThreadID)
{
    uint2 halfRes;
    t_OutSurfelGI.GetDimensions(halfRes.x, halfRes.y);

    const uint2 halfPos = dispatchThreadId.xy;

    if (halfPos.x >= halfRes.x || halfPos.y >= halfRes.y)
    {
        return;
    }

    const float4 rawGI = t_InRawSurfelGI[halfPos];

    if (rawGI.a <= 0.0f)
    {
        t_OutSurfelGI[halfPos] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }

    const float4 denoised = nrd_reblur_unpack_radiance_and_norm_hit_dist(t_InDenoisedRadiance[halfPos]);
    t_OutSurfelGI[halfPos] = float4(max(float3(0.0f), denoised.rgb), 1.0f);
}
