import renderer.nrd.nrd;

[[vk::binding(0, 0), vk::image_format("rgba16f")]]
RWTexture2D<float4> t_InSurfelGI;
[[vk::binding(1, 0)]]
Texture2D<float> t_InViewZ;
[[vk::binding(2, 0)]]
Texture2D<float4> t_InNormalRoughness;
[[vk::binding(3, 0)]]
Texture2D<float2> t_InMotionVectors;

[[vk::binding(4, 0), vk::image_format("rgba16f")]]
RWTexture2D<float4> t_OutRadianceHitDist;
[[vk::binding(5, 0), vk::image_format("r32f")]]
RWTexture2D<float> t_OutHalfViewZ;
[[vk::binding(6, 0), vk::image_format("rgb10_a2")]]
RWTexture2D<float4> t_OutHalfNormalRoughness;
[[vk::binding(7, 0), vk::image_format("rg16f")]]
RWTexture2D<float2> t_OutHalfMotionVectors;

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

    uint2 fullRes;
    t_InViewZ.GetDimensions(fullRes.x, fullRes.y);

    const uint2 srcPos = min(halfPos * 2u, fullRes - 1u);

    const float4 gi = t_InSurfelGI[halfPos];
    const float3 radiance = gi.a > 0.0f ? max(float3(0.0f), gi.rgb / gi.a) : float3(0.0f);

    t_OutRadianceHitDist[halfPos] = nrd_reblur_pack_radiance_and_norm_hit_dist(radiance, 1.0f, true);
    t_OutHalfViewZ[halfPos] = t_InViewZ.Load(int3(srcPos, 0));
    t_OutHalfNormalRoughness[halfPos] = t_InNormalRoughness.Load(int3(srcPos, 0));
    t_OutHalfMotionVectors[halfPos] = t_InMotionVectors.Load(int3(srcPos, 0));
}
