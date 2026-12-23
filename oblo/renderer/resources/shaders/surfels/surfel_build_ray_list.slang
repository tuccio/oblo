import renderer.config;
import renderer.random.random;
import renderer.utility.compute_utility;
import surfels.surfel_data;

[[vk::binding(12, 0)]]
StructuredBuffer<uint> b_TotalRayCount;
[[vk::binding(SURFEL_DATA_BINDING, 0)]]
StructuredBuffer<surfel_data> b_SurfelsData;
[[vk::binding(SURFEL_RAY_COUNTER_BINDING, 0)]]
RWStructuredBuffer<uint> b_RayCounter;
[[vk::binding(SURFEL_RAY_TO_SURFEL_BINDING, 0)]]
RWStructuredBuffer<uint> b_RayToSurfel;
[[vk::binding(SURFEL_RAY_RANGES_BINDING, 0)]]
RWStructuredBuffer<uint2> b_SurfelRayRanges;

#ifdef SURFEL_METRICS_ENABLED
[[vk::binding(SURFEL_METRICS_BINDING, 0)]]
RWStructuredBuffer<surfel_metrics> b_SurfelsMetrics;
#endif

struct push_constants
{
    uint maxSurfels;
    uint maxRayPaths;
    uint randomSeed;
};

[[vk::push_constant]]
push_constants c_PushConstants;

[shader("compute")]
[numthreads(oblo.subgroup_size, 1, 1)]
void main(uint3 dispatchThreadId: SV_DispatchThreadID)
{
    const uint surfelId = calculate_global_invocation_index(dispatchThreadId, uint3(oblo.subgroup_size, 1u, 1u));
    uint numRays = 0u;

    if (surfelId < c_PushConstants.maxSurfels)
    {
        const surfel_data surfel = b_SurfelsData[surfelId];

        if (surfel_data_is_alive(surfel))
        {
            uint seed = random_seed(c_PushConstants.randomSeed, surfelId);
            numRays = surfel.requestedRays;
            const uint totalRayCount = b_TotalRayCount[0];

            if (totalRayCount > c_PushConstants.maxRayPaths && totalRayCount > 0u)
            {
                const float numRaysFloat = float(numRays * c_PushConstants.maxRayPaths) / float(totalRayCount);
                const bool extraRay = random_uniform_1d(seed) < frac(numRaysFloat);
                numRays = uint(numRaysFloat) + (extraRay ? 1u : 0u);
            }
        }
    }

    const uint waveTotal = WaveActiveSum(numRays);
    const uint waveOffset = WavePrefixSum(numRays);
    uint waveBase = 0u;

    if (WaveIsFirstLane() && waveTotal > 0u)
    {
        InterlockedAdd(b_RayCounter[0], waveTotal, waveBase);
    }

    waveBase = WaveReadLaneFirst(waveBase);

    if (surfelId >= c_PushConstants.maxSurfels)
    {
        return;
    }

    const uint offset = waveBase + waveOffset;
    const uint clampedCount =
        offset < c_PushConstants.maxRayPaths ? min(numRays, c_PushConstants.maxRayPaths - offset) : 0u;

    b_SurfelRayRanges[surfelId] = uint2(offset, clampedCount);

    for (uint i = 0u; i < clampedCount; ++i)
    {
        b_RayToSurfel[offset + i] = surfelId;
    }

#ifdef SURFEL_METRICS_ENABLED
    if (clampedCount > 0u)
    {
        InterlockedAdd(b_SurfelsMetrics[0].primaryRayCasts, clampedCount);
    }
#endif
}
