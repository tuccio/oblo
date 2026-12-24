import renderer.nrd.nrd;

[[vk::binding(0, 0), vk::image_format("rgba16f")]]
RWTexture2D<float4> t_InSurfelGI;
[[vk::binding(1, 0), vk::image_format("rgba16f")]]
RWTexture2D<float4> t_OutRadianceHitDist;

[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 dispatchThreadId: SV_DispatchThreadID)
{
    uint2 resolution;
    t_OutRadianceHitDist.GetDimensions(resolution.x, resolution.y);

#if HALF_RES != 0
    const uint2 packedSize = resolution;
#else
    const uint2 packedSize = uint2((resolution.x + 1u) >> 1u, resolution.y);
#endif

    const uint2 pos = dispatchThreadId.xy;

    if (pos.x >= packedSize.x || pos.y >= packedSize.y)
    {
        return;
    }

    const float4 gi = t_InSurfelGI[pos];
    const float3 radiance = gi.a > 0.0f ? max(float3(0.0f), gi.rgb / gi.a) : float3(0.0f);

    t_OutRadianceHitDist[pos] = nrd_reblur_pack_radiance_and_norm_hit_dist(radiance, 1.0f, true);
}
