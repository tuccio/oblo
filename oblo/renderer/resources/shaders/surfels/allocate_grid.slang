import renderer.config;
import renderer.debug.printf;
import renderer.utility.compute_utility;
import surfels.surfel_data;

[[vk::binding(SURFEL_GRID_BINDING, 0)]] RWStructuredBuffer<uint> b_SurfelsGrid;
[[vk::binding(SURFEL_GRID_HASH_BINDING, 0)]] StructuredBuffer<uint> b_SurfelsGridHashMap;
[[vk::binding(SURFEL_GRID_DATA_BINDING, 0)]] RWStructuredBuffer<uint> b_SurfelsGridData;

#ifdef SURFEL_METRICS_ENABLED
[[vk::binding(SURFEL_METRICS_BINDING, 0)]] RWStructuredBuffer<surfel_metrics> b_SurfelsMetrics;
#endif

[shader("compute")]
[numthreads(OBLO_SUBGROUP_SIZE, 1, 1)]
void main(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    const uint maxSurfels = b_SurfelsGrid[7u];
    const uint cellIndex = calculate_global_invocation_index(dispatchThreadId, uint3(OBLO_SUBGROUP_SIZE, 1u, 1u));
    const uint maxCells = b_SurfelsGridHashMap[0u] + 1u;

    if (cellIndex >= maxCells)
    {
        return;
    }

    const uint cellWordOffset = (SURFEL_GRID_HEADER_SIZE >> 2u) + cellIndex * 2u;
    const uint surfelsCount = b_SurfelsGrid[cellWordOffset];

    if (surfelsCount == 0u)
    {
        return;
    }

    uint surfelsBegin;
    InterlockedAdd(b_SurfelsGridData[0u], surfelsCount, surfelsBegin);

    const uint maxEntries = SURFEL_EXPECTED_MULTIPLICITY * maxSurfels;

#ifdef SURFEL_METRICS_ENABLED
    if (surfelsBegin + surfelsCount >= maxEntries)
    {
        InterlockedAdd(b_SurfelsMetrics[0].surfelsExcessAllocations, 1u);
    }
#endif

    if (surfelsBegin + surfelsCount > maxEntries)
    {
        if (OBLO_DEBUG_PRINTF_ENABLED)
        {
            printf("Failed to allocate at %u Count: [%u %u] [max: %u]\n",
                cellIndex, surfelsBegin, surfelsCount, maxEntries);
        }

        b_SurfelsGrid[cellWordOffset] = 0u;
        return;
    }

    b_SurfelsGrid[cellWordOffset + 1u] = surfelsBegin;
}
