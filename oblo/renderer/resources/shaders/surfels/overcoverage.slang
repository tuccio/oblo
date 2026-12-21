import renderer.config;
import renderer.utility.hash_map;
import surfels.surfel_data;

[[vk::binding(SURFEL_DATA_BINDING, 0)]] StructuredBuffer<surfel_data> b_SurfelsData;
[[vk::binding(SURFEL_GRID_BINDING, 0)]] ByteAddressBuffer b_SurfelsGrid;
[[vk::binding(SURFEL_GRID_HASH_BINDING, 0)]] ByteAddressBuffer b_SurfelsGridHashMap;
[[vk::binding(SURFEL_GRID_DATA_BINDING, 0)]] ByteAddressBuffer b_SurfelsGridData;
[[vk::binding(SURFEL_LAST_USAGE_BINDING, 0)]] RWStructuredBuffer<uint> b_SurfelsLastUsage;

bool find_grid_entry(surfel_grid_header header, uint hashMask, int3 cell, out uint outIndex)
{
    const uint hash = surfel_grid_cell_hash(header, cell);

    for (uint i = 0u; i < SURFEL_HASH_MAX_PROBES; ++i)
    {
        const uint cellIndex = hash_map_index_probe(hash, i, hashMask);
        const hash_map_entry entry = b_SurfelsGridHashMap.Load<hash_map_entry>(surfel_hash_entry_offset(cellIndex));

        bool keepSearching;
        if (hash_map_try_find(entry, hash, keepSearching))
        {
            outIndex = cellIndex;
            return true;
        }

        if (!keepSearching)
        {
            break;
        }
    }

    outIndex = 0u;
    return false;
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

    const int3 cell = surfel_grid_find_cell(gridHeader, surfel.positionWS);

    if (!surfel_grid_has_cell(gridHeader, cell))
    {
        return;
    }

    const uint hashMask = b_SurfelsGridHashMap.Load<uint>(0u);
    uint cellIndex;

    if (!find_grid_entry(gridHeader, hashMask, cell, cellIndex))
    {
        return;
    }

    const surfel_grid_cell gridCell = b_SurfelsGrid.Load<surfel_grid_cell>(surfel_grid_cell_offset(cellIndex));
    const float radius2 = surfel.radius * surfel.radius;

    for (surfel_grid_cell_iterator it = surfel_grid_cell_iterator_begin(gridCell);
         surfel_grid_cell_iterator_has_next(it);
         surfel_grid_cell_iterator_advance(it))
    {
        const uint otherSurfelId = b_SurfelsGridData.Load<uint>(surfel_grid_data_offset(it.index));

        if (otherSurfelId <= surfelId)
        {
            continue;
        }

        const surfel_data other = b_SurfelsData[otherSurfelId];

        if (dot(surfel.normalWS, other.normalWS) < 0.75f)
        {
            continue;
        }

        const float3 pToS = other.positionWS - surfel.positionWS;
        const float distance2 = dot(pToS, pToS);
        const float otherRadius2 = other.radius * other.radius;

        if (distance2 * 1.5f < SURFEL_SHARING_SPAWN_SCALE * min(radius2, otherRadius2))
        {
            b_SurfelsLastUsage[surfelId] = 0u;
            return;
        }
    }
}
