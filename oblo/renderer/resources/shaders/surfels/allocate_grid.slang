import renderer.config;
import renderer.debug.printf;
import renderer.utility.compute_utility;
import surfels.surfel_data;

[[vk::binding(SURFEL_GRID_BINDING, 0)]] RWStructuredBuffer<uint> b_SurfelsGrid;
[[vk::binding(SURFEL_GRID_HASH_BINDING, 0)]] StructuredBuffer<uint> b_SurfelsGridHashMap;
[[vk::binding(SURFEL_GRID_DATA_BINDING, 0)]] RWStructuredBuffer<uint> b_SurfelsGridData;
[[vk::binding(SURFEL_METRICS_BINDING, 0)]] RWStructuredBuffer<surfel_metrics> b_SurfelsMetrics;

void allocate_grid_dispatch<let MetricsEnabled : bool>(uint3 dispatchThreadId)
{
    const uint maxSurfels = b_SurfelsGrid[7u];
    const uint cellIndex = calculate_global_invocation_index(dispatchThreadId, uint3(oblo.subgroup_size, 1u, 1u));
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

    if (MetricsEnabled && surfelsBegin + surfelsCount >= maxEntries)
    {
        InterlockedAdd(b_SurfelsMetrics[0].surfelsExcessAllocations, 1u);
    }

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

[shader("compute")]
[numthreads(oblo.subgroup_size, 1, 1)]
void main(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    allocate_grid_dispatch<false>(dispatchThreadId);
}

[shader("compute")]
[numthreads(oblo.subgroup_size, 1, 1)]
void main_metrics(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    allocate_grid_dispatch<true>(dispatchThreadId);
}
