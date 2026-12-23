import deferred.gbuffer;
import renderer.quad;
import renderer.random.random;
import renderer.random.sampling;

[[vk::binding(8, 0)]]
RaytracingAccelerationStructure u_SceneTLAS;

[[vk::binding(4, 0)]]
[[vk::image_format("r8")]]
RWTexture2D<float> t_InDisocclusionMask;
[[vk::binding(5, 0)]]
[[vk::image_format("rg16f")]]
RWTexture2D<float2> t_InMotionVectors;

[[vk::binding(10, 0)]]
[[vk::image_format("rgba16f")]]
RWTexture2D<float4> t_InGBuffer0;
[[vk::binding(11, 0)]]
[[vk::image_format("rgba16f")]]
RWTexture2D<float4> t_InGBuffer1;

[[vk::binding(12, 0)]]
Texture2D<float> t_InHistory;
[[vk::binding(13, 0)]]
[[vk::image_format("r8")]]
RWTexture2D<float> t_OutAO;
[[vk::binding(14, 0)]]
[[vk::image_format("r8ui")]]
RWTexture2D<uint> t_InOutSamplesCount;

struct push_constants
{
    uint randomSeed;
    float aoBias;
    float aoMaxDistance;
    float aoMaxHistoryWeight;
    uint frameIndex;
};

[[vk::push_constant]]
push_constants c_PushConstants;

void write_ao_output(uint2 blockOrigin, uint2 resolution, float value)
{
    if (HALF_RES != 0)
    {
        [unroll]
        for (uint dy = 0u; dy < 2u; ++dy)
        {
            [unroll]
            for (uint dx = 0u; dx < 2u; ++dx)
            {
                const uint2 p = blockOrigin + uint2(dx, dy);
                if (p.x < resolution.x && p.y < resolution.y)
                {
                    t_OutAO[p] = value;
                }
            }
        }
    }
    else
    {
        t_OutAO[blockOrigin] = value;
    }
}

[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 groupId: SV_GroupID, uint groupIndex: SV_GroupIndex)
{
    const uint2 threadCoord = groupId.xy * 8u + quad_remap_lane_8x8(groupIndex);

    uint2 resolution;
    t_InGBuffer0.GetDimensions(resolution.x, resolution.y);

    const uint2 blockOrigin = (HALF_RES != 0) ? threadCoord * 2u : threadCoord;

    if (blockOrigin.x >= resolution.x || blockOrigin.y >= resolution.y)
    {
        return;
    }

    const uint2 jitterOffset = (HALF_RES != 0)
        ? uint2(c_PushConstants.frameIndex & 1u, (c_PushConstants.frameIndex >> 1u) & 1u)
        : uint2(0u, 0u);
    const uint2 screenPos = min(blockOrigin + jitterOffset, resolution - 1u);

    gbuffer0 g0;
    gbuffer_unpack(g0, t_InGBuffer0[screenPos]);

    if (g0.roughness < 0.0f)
    {
        write_ao_output(blockOrigin, resolution, 1.0f);
        return;
    }

    gbuffer1 g1;
    gbuffer_unpack(g1, t_InGBuffer1[screenPos]);

    const float tMin = c_PushConstants.aoBias;
    const float tMax = c_PushConstants.aoMaxDistance;

    uint seed = random_seed(screenPos.y * resolution.x + screenPos.x, c_PushConstants.randomSeed);

    const float3 normalWS = normalize(g1.normal);
    const float3 direction = random_sample_cosine_hemisphere(normalWS, random_uniform_2d(seed));

    RayDesc rayDesc;
    rayDesc.Origin = g0.position;
    rayDesc.TMin = tMin;
    rayDesc.Direction = direction;
    rayDesc.TMax = tMax;

    RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_SKIP_CLOSEST_HIT_SHADER> query;
    query.TraceRayInline(u_SceneTLAS, RAY_FLAG_NONE, 0xff, rayDesc);
    query.Proceed();

    const float hitDist = query.CommittedStatus() == COMMITTED_TRIANGLE_HIT ? query.CommittedRayT() : tMax;
    write_ao_output(blockOrigin, resolution, clamp(hitDist / max(tMax, 1e-4f), 0.0f, 1.0f));
}
