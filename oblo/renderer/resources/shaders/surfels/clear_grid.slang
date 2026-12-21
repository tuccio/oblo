import renderer.config;
import renderer.utility.compute_utility;
import renderer.utility.hash_map;
import surfels.surfel_data;

[[vk::binding(0, 0)]] RWStructuredBuffer<uint> b_SurfelsGridFill;
[[vk::binding(SURFEL_GRID_BINDING, 0)]] RWStructuredBuffer<uint> b_SurfelsGrid;
[[vk::binding(SURFEL_GRID_HASH_BINDING, 0)]] RWStructuredBuffer<uint> b_SurfelsGridHashMap;
[[vk::binding(SURFEL_GRID_DATA_BINDING, 0)]] RWStructuredBuffer<uint> b_SurfelsGridData;

struct push_constants
{
    surfel_grid_header gridHeader;
    uint gridHashMask;
};

[[vk::push_constant]] push_constants c_PushConstants;

[shader("compute")]
[numthreads(OBLO_SUBGROUP_SIZE, 1, 1)]
void main(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    const uint hashEntriesCount = c_PushConstants.gridHashMask + 1u;
    const uint cellIndex = calculate_global_invocation_index(dispatchThreadId, uint3(OBLO_SUBGROUP_SIZE, 1u, 1u));

    if (cellIndex == 0u)
    {
        surfel_grid_header_store(b_SurfelsGrid, c_PushConstants.gridHeader);
        b_SurfelsGridData[0u] = 0u;
        b_SurfelsGridHashMap[0u] = c_PushConstants.gridHashMask;
    }

    if (cellIndex >= hashEntriesCount)
    {
        return;
    }

    b_SurfelsGrid[surfel_grid_cell_word(cellIndex)] = 0u;
    b_SurfelsGridFill[cellIndex] = 0u;
    b_SurfelsGridHashMap[surfel_hash_entry_word(cellIndex) + 1u] = HASH_MAP_EMPTY_ID;
}
