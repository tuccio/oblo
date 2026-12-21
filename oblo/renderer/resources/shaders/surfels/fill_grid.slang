import renderer.config;
import renderer.debug.printf;
import renderer.utility.hash_map;
import surfels.surfel_data;

[[vk::binding(0, 0)]] RWStructuredBuffer<uint> b_SurfelsGridFill;
[[vk::binding(SURFEL_DATA_BINDING, 0)]] StructuredBuffer<surfel_data> b_SurfelsData;
[[vk::binding(SURFEL_GRID_BINDING, 0)]] ByteAddressBuffer b_SurfelsGrid;
[[vk::binding(SURFEL_GRID_HASH_BINDING, 0)]] ByteAddressBuffer b_SurfelsGridHashMap;
[[vk::binding(SURFEL_GRID_DATA_BINDING, 0)]] RWByteAddressBuffer b_SurfelsGridData;

void commit_to_grid(surfel_grid_header gridHeader, uint hashMask, uint surfelId, int3 cell)
{
    const uint hash = surfel_grid_cell_hash(gridHeader, cell);

    for (uint i = 0u; i < SURFEL_HASH_MAX_PROBES; ++i)
    {
        const uint cellIndex = hash_map_index_probe(hash, i, hashMask);
        const hash_map_entry entry = b_SurfelsGridHashMap.Load<hash_map_entry>(surfel_hash_entry_offset(cellIndex));

        bool keepSearching;
        if (hash_map_try_find(entry, hash, keepSearching))
        {
            const surfel_grid_cell gridCell = b_SurfelsGrid.Load<surfel_grid_cell>(surfel_grid_cell_offset(cellIndex));
            uint surfelIndex;
            InterlockedAdd(b_SurfelsGridFill[cellIndex], 1u, surfelIndex);

            if (surfelIndex < gridCell.surfelsCount)
            {
                b_SurfelsGridData.Store<uint>(surfel_grid_data_offset(gridCell.surfelsBegin + surfelIndex), surfelId);
            }
            else if (OBLO_DEBUG_PRINTF_ENABLED)
            {
                printf("surfelIndex >= surfelsCount -> [%u %u]\n", surfelIndex, gridCell.surfelsCount);
            }

            return;
        }
        else if (!keepSearching)
        {
            return;
        }
    }
}

[shader("compute")]
[numthreads(OBLO_SUBGROUP_SIZE, 1, 1)]
void main(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    const uint surfelId = dispatchThreadId.x;
    const surfel_grid_header gridHeader = b_SurfelsGrid.Load<surfel_grid_header>(0u);

    if (surfelId >= gridHeader.maxSurfels)
    {
        return;
    }

    const surfel_data surfel = b_SurfelsData[surfelId];

    if (!surfel_data_is_alive(surfel))
    {
        return;
    }

    const uint hashMask = b_SurfelsGridHashMap.Load<uint>(0u);
    const float3 coordsMin = surfel.positionWS - surfel.radius * SURFEL_SHARING_SCALE;
    const float3 coordsMax = surfel.positionWS + surfel.radius * SURFEL_SHARING_SCALE;
    const int3 cellMin = surfel_grid_find_cell(gridHeader, coordsMin);
    const int3 cellMax = surfel_grid_find_cell(gridHeader, coordsMax);

    for (int x = cellMin.x; x <= cellMax.x; ++x)
    {
        for (int y = cellMin.y; y <= cellMax.y; ++y)
        {
            for (int z = cellMin.z; z <= cellMax.z; ++z)
            {
                const int3 neighboringCell = int3(x, y, z);
                if (surfel_grid_has_cell(gridHeader, neighboringCell))
                {
                    commit_to_grid(gridHeader, hashMask, surfelId, neighboringCell);
                }
            }
        }
    }
}
