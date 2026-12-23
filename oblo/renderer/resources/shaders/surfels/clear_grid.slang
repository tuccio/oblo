import renderer.config;
import renderer.utility.compute_utility;
import renderer.utility.hash_map;
import surfels.surfel_data;

[[vk::binding(0, 0)]]
RWStructuredBuffer<uint> b_SurfelsGridFill;
[[vk::binding(SURFEL_GRID_BINDING, 0)]]
RWStructuredBuffer<surfel_grid_cell> b_SurfelsGrid;
[[vk::binding(SURFEL_GRID_HEADER_BINDING, 0)]]
RWStructuredBuffer<surfel_grid_header> b_SurfelsGridHeader;
[[vk::binding(SURFEL_GRID_HASH_BINDING, 0)]]
RWStructuredBuffer<hash_map_entry> b_SurfelsGridHashMap;
[[vk::binding(SURFEL_GRID_DATA_COUNTER_BINDING, 0)]]
RWStructuredBuffer<uint> b_SurfelsGridDataCounter;

struct push_constants
{
    surfel_grid_header gridHeader;
};

[[vk::push_constant]]
push_constants c_PushConstants;

[shader("compute")]
[numthreads(oblo.subgroup_size, 1, 1)]
void main(uint3 dispatchThreadId: SV_DispatchThreadID)
{
    const uint hashEntriesCount = c_PushConstants.gridHeader.hashMask + 1u;
    const uint cellIndex = calculate_global_invocation_index(dispatchThreadId, uint3(oblo.subgroup_size, 1u, 1u));

    if (cellIndex == 0u)
    {
        b_SurfelsGridHeader[0] = c_PushConstants.gridHeader;
        b_SurfelsGridDataCounter[0] = 0u;
    }

    if (cellIndex >= hashEntriesCount)
    {
        return;
    }

    b_SurfelsGrid[cellIndex].surfelsCount = 0u;
    b_SurfelsGridFill[cellIndex] = 0u;
    b_SurfelsGridHashMap[cellIndex].id = HASH_MAP_EMPTY_ID;
}
