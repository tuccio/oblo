import renderer.config;
import renderer.utility.hash_map;
import surfels.surfel_data;

[[vk::binding(0, 0)]] RWStructuredBuffer<uint> b_SurfelsGridFill;
[[vk::binding(SURFEL_GRID_BINDING, 0)]] RWByteAddressBuffer b_SurfelsGrid;
[[vk::binding(SURFEL_GRID_HASH_BINDING, 0)]] RWByteAddressBuffer b_SurfelsGridHashMap;
[[vk::binding(SURFEL_GRID_DATA_BINDING, 0)]] RWByteAddressBuffer b_SurfelsGridData;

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
    const uint cellIndex = dispatchThreadId.x;

    if (cellIndex == 0u)
    {
        b_SurfelsGrid.Store<surfel_grid_header>(0u, c_PushConstants.gridHeader);
        b_SurfelsGridData.Store<uint>(0u, 0u);
        b_SurfelsGridHashMap.Store<uint>(0u, c_PushConstants.gridHashMask);
    }

    if (cellIndex >= hashEntriesCount)
    {
        return;
    }

    b_SurfelsGrid.Store<uint>(surfel_grid_cell_offset(cellIndex), 0u);
    b_SurfelsGridFill[cellIndex] = 0u;
    b_SurfelsGridHashMap.Store<uint>(surfel_hash_entry_offset(cellIndex) + 4u, HASH_MAP_EMPTY_ID);
}
