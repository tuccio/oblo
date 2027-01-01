module contribution;

import renderer.utility.hash_map;
import surfels.surfel_data;

public float3 surfel_calculate_contribution(float3 position,
    float3 normal,
    uint usagePenalty,
    StructuredBuffer<surfel_data> surfelsData,
    StructuredBuffer<surfel_grid_cell> surfelsGrid,
    StructuredBuffer<surfel_grid_header> surfelsGridHeader,
    StructuredBuffer<hash_map_entry> surfelsGridHashMap,
    StructuredBuffer<uint> surfelsGridData,
    StructuredBuffer<surfel_lighting_data> surfelsLighting,
    RWStructuredBuffer<uint> surfelsLastUsage,
    bool updateUsage)
{
    float3 irradiance = float3(0.0f);
    float weightSum = 0.0f;

    const surfel_grid_header header = surfelsGridHeader[0];
    const int3 cell = surfel_grid_find_cell(header, position);

    if (surfel_grid_has_cell(header, cell))
    {
        uint cellIndex;

        if (!surfel_find_grid_entry(surfelsGridHashMap, header, cell, cellIndex))
        {
            return irradiance;
        }

        float3 allSum = float3(0.0f);
        float allWeightSum = 0.0f;

        const uint usageTimestamp =
            header.currentTimestamp > usagePenalty ? header.currentTimestamp - usagePenalty : 0u;

        const surfel_grid_cell gridCell = surfelsGrid[cellIndex];

        const bool doUpdateUsage = updateUsage && ((header.currentTimestamp & 3u) == 0u);

        for (surfel_grid_cell_iterator it = surfel_grid_cell_iterator_begin(gridCell);
            surfel_grid_cell_iterator_has_next(it);
            surfel_grid_cell_iterator_advance(it))
        {
            const uint surfelId = surfelsGridData[it.index];
            const surfel_data surfel = surfelsData[surfelId];

            const float cosAngle = dot(surfel.normalWS, normal);
            if (cosAngle <= 0.0f)
            {
                continue;
            }

            const float3 pToS = surfel.positionWS - position;
            const float distance2 = dot(pToS, pToS);
            const float maxInfluenceDistance2 = max(1e-6f, SURFEL_SHARING_SCALE2 * surfel.radius * surfel.radius);

            if (distance2 >= maxInfluenceDistance2)
            {
                // Skip lighting fetch and plane/sqrt math for out-of-range surfels once we have coplanar coverage.
                if (weightSum > 1e-3f)
                {
                    continue;
                }

                const surfel_lighting_data surfelLight = surfelsLighting[surfelId];
                if (surfelLight.numSamples == 0u)
                {
                    continue;
                }

                const float s = saturate(float(surfelLight.numSamples) * (1.0f / 256.0f));
                const float samplesWeight = s * s * (3.0f - 2.0f * s);
                const float fallbackWeight = cosAngle * samplesWeight;

                allSum += fallbackWeight * surfelLight.irradiance;
                allWeightSum += fallbackWeight;
                continue;
            }

            const float normDist = saturate(sqrt(distance2 * rcp(maxInfluenceDistance2)));
            const float invDist = 1.0f - normDist;
            const float distanceWeight = invDist * invDist;

            // Reject surfels lying off the receiving surface plane (e.g. recessed window frames/sills)
            // while keeping a gentler hemisphere fallback so normal-mapped grooves never turn pure black.
            const float planeDistance = abs(dot(pToS, normal));
            const float maxPlaneDistance = max(1e-4f, surfel.radius * 0.5f);
            const float p = saturate(1.0f - planeDistance * rcp(maxPlaneDistance));
            const float planeWeight = p * p * (3.0f - 2.0f * p);

            if (doUpdateUsage && distanceWeight > 1e-5f && planeWeight > 1e-5f && cosAngle > 1e-5f)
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

            const float s = saturate(float(surfelLight.numSamples) * (1.0f / 256.0f));
            const float samplesWeight = s * s * (3.0f - 2.0f * s);
            const float fallbackWeight = cosAngle * samplesWeight;
            const float weight = fallbackWeight * planeWeight * distanceWeight;

            weightSum += weight;
            irradiance += weight * surfelLight.irradiance;

            allSum += fallbackWeight * surfelLight.irradiance;
            allWeightSum += fallbackWeight;
        }

        const float3 weightedAvg = weightSum < 1e-5f ? float3(0.0f) : irradiance / weightSum;
        const float3 gridAvg = allWeightSum <= 1e-5f ? float3(0.0f) : allSum / allWeightSum;

        // Only fall back to the broader cell average when no good coplanar surfel is available.
        const float blend = saturate(weightSum * 50.0f);
        irradiance = lerp(gridAvg, weightedAvg, blend);
    }

    return irradiance;
}
