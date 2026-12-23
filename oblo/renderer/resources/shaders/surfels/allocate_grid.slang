import renderer.config;
import renderer.debug.printf;
import renderer.utility.compute_utility;
import surfels.surfel_data;

[[vk::binding(SURFEL_GRID_BINDING, 0)]]
RWStructuredBuffer<surfel_grid_cell> b_SurfelsGrid;
[[vk::binding(SURFEL_GRID_HEADER_BINDING, 0)]]
StructuredBuffer<surfel_grid_header> b_SurfelsGridHeader;
[[vk::binding(SURFEL_GRID_DATA_COUNTER_BINDING, 0)]]
RWStructuredBuffer<uint> b_SurfelsGridDataCounter;
[[vk::binding(SURFEL_METRICS_BINDING, 0)]]
RWStructuredBuffer<surfel_metrics> b_SurfelsMetrics;

void allocate_grid_dispatch<let MetricsEnabled : bool>(uint3 dispatchThreadId)
{
    const surfel_grid_header gridHeader = b_SurfelsGridHeader[0];
    const uint cellIndex = calculate_global_invocation_index(dispatchThreadId, uint3(oblo.subgroup_size, 1u, 1u));
    const uint maxCells = gridHeader.hashMask + 1u;

    if (cellIndex >= maxCells)
    {
        return;
    }

    const uint surfelsCount = b_SurfelsGrid[cellIndex].surfelsCount;

    if (surfelsCount == 0u)
    {
        return;
    }

    uint surfelsBegin;
    InterlockedAdd(b_SurfelsGridDataCounter[0], surfelsCount, surfelsBegin);

    const uint maxEntries = SURFEL_EXPECTED_MULTIPLICITY * gridHeader.maxSurfels;

    if (MetricsEnabled && surfelsBegin + surfelsCount >= maxEntries)
    {
        InterlockedAdd(b_SurfelsMetrics[0].surfelsExcessAllocations, 1u);
    }

    if (surfelsBegin + surfelsCount > maxEntries)
    {
        if (OBLO_DEBUG_PRINTF_ENABLED)
        {
            printf("Failed to allocate at %u Count: [%u %u] [max: %u]\n",
                cellIndex,
                surfelsBegin,
                surfelsCount,
                maxEntries);
        }

        b_SurfelsGrid[cellIndex].surfelsCount = 0u;
        return;
    }

    b_SurfelsGrid[cellIndex].surfelsBegin = surfelsBegin;
}

[shader("compute")]
[numthreads(oblo.subgroup_size, 1, 1)]
void main(uint3 dispatchThreadId: SV_DispatchThreadID)
{
    allocate_grid_dispatch<false>(dispatchThreadId);
}

[shader("compute")]
[numthreads(oblo.subgroup_size, 1, 1)]
void main_metrics(uint3 dispatchThreadId: SV_DispatchThreadID)
{
    allocate_grid_dispatch<true>(dispatchThreadId);
}
