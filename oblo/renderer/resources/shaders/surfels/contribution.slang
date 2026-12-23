module contribution;

import renderer.utility.hash_map;
import surfels.surfel_data;

public bool surfel_find_grid_entry(
    StructuredBuffer<uint> surfelsGridHashMap, surfel_grid_header header, uint hashMask, int3 cell, out uint outIndex)
{
    const uint hash = surfel_grid_cell_hash(header, cell);

    for (uint i = 0u; i < SURFEL_HASH_MAX_PROBES; ++i)
    {
        const uint cellIndex = hash_map_index_probe(hash, i, hashMask);
        const hash_map_entry entry = surfel_hash_entry_load(surfelsGridHashMap, cellIndex);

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

public float3 surfel_calculate_contribution(float3 position,
    float3 normal,
    uint usagePenalty,
    StructuredBuffer<surfel_data> surfelsData,
    StructuredBuffer<uint> surfelsGrid,
    StructuredBuffer<uint> surfelsGridHashMap,
    StructuredBuffer<uint> surfelsGridData,
    StructuredBuffer<surfel_lighting_data> surfelsLighting,
    RWStructuredBuffer<uint> surfelsLastUsage,
    bool updateUsage = true)
{
    float3 irradiance = float3(0.0f);
    float weightSum = 0.0f;

    const surfel_grid_header header = surfel_grid_header_load(surfelsGrid);
    const int3 cell = surfel_grid_find_cell(header, position);

    if (surfel_grid_has_cell(header, cell))
    {
        const uint hashMask = surfelsGridHashMap[0u];
        uint cellIndex;

        if (!surfel_find_grid_entry(surfelsGridHashMap, header, hashMask, cell, cellIndex))
        {
            return irradiance;
        }

        float3 allSum = float3(0.0f);
        float allWeightSum = 0.0f;

        const uint usageTimestamp =
            header.currentTimestamp > usagePenalty ? header.currentTimestamp - usagePenalty : 0u;

        const surfel_grid_cell gridCell = surfel_grid_cell_load(surfelsGrid, cellIndex);

        for (surfel_grid_cell_iterator it = surfel_grid_cell_iterator_begin(gridCell);
            surfel_grid_cell_iterator_has_next(it);
            surfel_grid_cell_iterator_advance(it))
        {
            const uint surfelId = surfelsGridData[surfel_grid_data_word(it.index)];
            const surfel_data surfel = surfelsData[surfelId];

            const float angleWeight = dot(surfel.normalWS, normal);
            if (angleWeight <= 0.0f)
            {
                continue;
            }

            const float3 pToS = surfel.positionWS - position;
            const float distance2 = dot(pToS, pToS);
            const float maxInfluenceDistance2 = max(1e-6f, SURFEL_SHARING_SCALE2 * surfel.radius * surfel.radius);
            const float distanceWeight = max(0.0f, 1.0f - distance2 * rcp(maxInfluenceDistance2));

            if (updateUsage && distanceWeight > 1e-5f && angleWeight > 1e-5f)
            {
                if (surfelsLastUsage[surfelId] < usageTimestamp)
                {
                    uint unused;
                    InterlockedMax(surfelsLastUsage[surfelId], usageTimestamp, unused);
                }
            }

            const surfel_lighting_data surfelLight = surfelsLighting[surfelId];
            if (surfelLight.numSamples == 0u)
            {
                continue;
            }

            const float s = saturate(float(surfelLight.numSamples) * (1.0f / 32.0f));
            const float samplesWeight = s * s * (3.0f - 2.0f * s);
            const float fallbackWeight = angleWeight * samplesWeight;
            const float weight = fallbackWeight * distanceWeight;

            weightSum += weight;
            irradiance += weight * surfelLight.irradiance;

            allSum += fallbackWeight * surfelLight.irradiance;
            allWeightSum += fallbackWeight;
        }

        const float3 weightedAvg = weightSum < 1e-1f ? float3(0.0f) : irradiance / weightSum;

        if (weightSum < 1.0f)
        {
            const float3 gridAvg = allWeightSum <= 0.0f ? float3(0.0f) : allSum / allWeightSum;
            irradiance = lerp(gridAvg, weightedAvg, weightSum);
        }
        else
        {
            irradiance = weightedAvg;
        }
    }

    return irradiance;
}
