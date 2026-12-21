import renderer.config;
import renderer.debug.printf;
import surfels.surfel_data;

[[vk::binding(SURFEL_GRID_BINDING, 0)]] RWByteAddressBuffer b_SurfelsGrid;
[[vk::binding(SURFEL_GRID_HASH_BINDING, 0)]] ByteAddressBuffer b_SurfelsGridHashMap;
[[vk::binding(SURFEL_GRID_DATA_BINDING, 0)]] RWByteAddressBuffer b_SurfelsGridData;

#ifdef SURFEL_METRICS_ENABLED
[[vk::binding(SURFEL_METRICS_BINDING, 0)]] RWStructuredBuffer<surfel_metrics> b_SurfelsMetrics;
#endif

[shader("compute")]
[numthreads(OBLO_SUBGROUP_SIZE, 1, 1)]
void main(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    const surfel_grid_header gridHeader = b_SurfelsGrid.Load<surfel_grid_header>(0u);
    const uint cellIndex = dispatchThreadId.x;
    const uint maxCells = b_SurfelsGridHashMap.Load<uint>(0u) + 1u;

    if (cellIndex >= maxCells)
    {
        return;
    }

    const uint cellOffset = surfel_grid_cell_offset(cellIndex);
    const uint surfelsCount = b_SurfelsGrid.Load<uint>(cellOffset);

    if (surfelsCount == 0u)
    {
        return;
    }

    uint surfelsBegin;
    b_SurfelsGridData.InterlockedAdd(0u, surfelsCount, surfelsBegin);

    const uint maxEntries = SURFEL_EXPECTED_MULTIPLICITY * gridHeader.maxSurfels;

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

        b_SurfelsGrid.Store<uint>(cellOffset, 0u);
        return;
    }

    b_SurfelsGrid.Store<uint>(cellOffset + 4u, surfelsBegin);
}
