import renderer.nrd.nrd;

[[vk::binding(0, 0), vk::image_format("rgba16f")]]
RWTexture2D<float4> t_InSurfelGI;
[[vk::binding(1, 0), vk::image_format("rgba16f")]]
RWTexture2D<float4> t_OutRadianceHitDist;

[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 dispatchThreadId: SV_DispatchThreadID)
{
    uint2 halfRes;
    t_OutRadianceHitDist.GetDimensions(halfRes.x, halfRes.y);

    const uint2 halfPos = dispatchThreadId.xy;

    if (halfPos.x >= halfRes.x || halfPos.y >= halfRes.y)
    {
        return;
    }

    const float4 gi = t_InSurfelGI[halfPos];
    const float3 radiance = gi.a > 0.0f ? max(float3(0.0f), gi.rgb / gi.a) : float3(0.0f);

    t_OutRadianceHitDist[halfPos] = nrd_reblur_pack_radiance_and_norm_hit_dist(radiance, 1.0f, true);
}
