#ifndef OBLO_INCLUDE_SURFELS_CONTRIBUTION
#define OBLO_INCLUDE_SURFELS_CONTRIBUTION

#include <surfels/buffers/surfel_data_r>
#include <surfels/buffers/surfel_grid_data_r>
#include <surfels/buffers/surfel_grid_r>
#include <surfels/buffers/surfel_lighting_data_in_r>

layout(std430, binding = SURFEL_LAST_USAGE_BINDING) restrict buffer b_SurfelsLastUsage
{
    uint g_SurfelLastUsage[];
};

vec3 surfel_calculate_contribution(in vec3 position, in vec3 normal)
{
    vec3 irradiance = vec3(0);
    float weightSum = 0;

    const ivec3 cell = surfel_grid_find_cell(g_SurfelGridHeader, position);

    if (surfel_grid_has_cell(g_SurfelGridHeader, cell))
    {
        vec3 allSum = vec3(0);
        float allWeightSum = 0;

        const uint cellHash = surfel_grid_cell_hash(g_SurfelGridHeader, cell);

        uint cellIndex;

        if (!surfel_grid_hash_find_entry(cell, cellIndex))
        {
            return irradiance;
        }

        const surfel_grid_cell gridCell = g_SurfelGridCells[cellIndex];

        surfel_grid_cell_iterator cellIt = surfel_grid_cell_iterator_begin(gridCell);

        const uint currentTimestamp = g_SurfelGridHeader.currentTimestamp;

        for (; surfel_grid_cell_iterator_has_next(cellIt); surfel_grid_cell_iterator_advance(cellIt))
        {
            const uint surfelId = surfel_grid_cell_iterator_get(cellIt);
            const surfel_data surfel = g_SurfelData[surfelId];

            const surfel_lighting_data surfelLight = g_InSurfelsLighting[surfelId];

            const vec3 surfelPosition = surfel_data_world_position(surfel);
            const vec3 surfelNormal = surfel_data_world_normal(surfel);

            const vec3 pToS = surfelPosition - position;

            const float distance2 = dot(pToS, pToS);
            const float maxInfluenceDistance2 = max(1e-6, SURFEL_SHARING_SCALE2 * surfel.radius * surfel.radius);

            // We weigh based on alignment with surfels normal, distance and number of samples
            const float angleWeight = max(dot(surfelNormal, normal), 0);
            const float distanceWeight = max(0, 1 - distance2 / maxInfluenceDistance2);
            const float samplesWeight = smoothstep(0, 1, min(surfelLight.numSamples / 32.f, 1));

            const float weight = angleWeight * distanceWeight * samplesWeight;

            const vec3 surfelContribution = weight * surfelLight.irradiance;

            weightSum += weight;
            irradiance += surfelContribution;

            const float fallbackWeight = angleWeight * samplesWeight;
            allSum += fallbackWeight * surfelLight.irradiance;
            allWeightSum += fallbackWeight;

            if (distanceWeight > 1e-5 && angleWeight > 1e-5)
            {
#ifdef SURFEL_CONTRIBUTION_SECONDARY_BOUNCE
                const uint usageTimestamp = currentTimestamp > SURFEL_SECONDARY_USAGE_PRIORITY_PENALTY
                    ? currentTimestamp - SURFEL_SECONDARY_USAGE_PRIORITY_PENALTY
                    : 0u;
                atomicMax(g_SurfelLastUsage[surfelId], usageTimestamp);
#else
                atomicMax(g_SurfelLastUsage[surfelId], currentTimestamp);
#endif
            }
        }

        const vec3 weightedAvg = weightSum < 1e-1 ? vec3(0) : irradiance / weightSum;

        if (weightSum < 1)
        {
            const vec3 gridAvg = allWeightSum <= 0.f ? vec3(0) : allSum / allWeightSum;
            irradiance = mix(gridAvg, weightedAvg, weightSum);
        }
        else
        {
            irradiance = weightedAvg;
        }
    }

    return irradiance;
}

#endif