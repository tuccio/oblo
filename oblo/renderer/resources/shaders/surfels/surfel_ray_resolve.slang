import renderer.config;
import renderer.utility.compute_utility;
import renderer.utility.hash_map;
import surfels.surfel_data;

[[vk::binding(SURFEL_DATA_BINDING, 0)]]
StructuredBuffer<surfel_data> b_SurfelsData;
[[vk::binding(SURFEL_GRID_BINDING, 0)]]
StructuredBuffer<surfel_grid_cell> b_SurfelsGrid;
[[vk::binding(SURFEL_GRID_HEADER_BINDING, 0)]]
StructuredBuffer<surfel_grid_header> b_SurfelsGridHeader;
[[vk::binding(SURFEL_GRID_HASH_BINDING, 0)]]
StructuredBuffer<hash_map_entry> b_SurfelsGridHashMap;
[[vk::binding(SURFEL_GRID_DATA_BINDING, 0)]]
StructuredBuffer<uint> b_SurfelsGridData;
[[vk::binding(SURFEL_LIGHTING_DATA_IN_BINDING, 0)]]
StructuredBuffer<surfel_lighting_data> b_InSurfelsLighting;
[[vk::binding(SURFEL_LIGHTING_DATA_OUT_BINDING, 0)]]
RWStructuredBuffer<surfel_lighting_data> b_OutSurfelsLighting;
[[vk::binding(SURFEL_LIGHT_ESTIMATOR_DATA_BINDING, 0)]]
RWStructuredBuffer<surfel_light_estimator_data> b_OutSurfelsLightEstimator;
[[vk::binding(SURFEL_RAY_RANGES_BINDING, 0)]]
StructuredBuffer<uint2> b_SurfelRayRanges;
[[vk::binding(SURFEL_RAY_RESULTS_BINDING, 0)]]
StructuredBuffer<float4> b_RayResults;

struct push_constants
{
    uint maxSurfels;
};

[[vk::push_constant]]
push_constants c_PushConstants;

float luminance(float3 c)
{
    return dot(c, float3(0.299f, 0.587f, 0.114f));
}

float3 clamp_firefly_by_luminance(float3 c, float maxLum)
{
    const float lum = luminance(c);
    if (lum > maxLum && lum > 1e-5f)
    {
        return c * (maxLum / lum);
    }

    return c;
}

float3 multiscale_mean_estimator(float3 y, float3 mean, inout surfel_light_estimator_data data, float shortWindowBlend)
{
    float3 shortMean = data.shortTermMean;
    float vbbr = data.varianceBasedBlendReduction;
    float3 variance = data.variance;
    float inconsistency = data.inconsistency;

    {
        const float3 dev = sqrt(max(float3(1e-5f), variance));
        const float3 highThreshold = 0.1f + shortMean + dev * 8.0f;
        y -= max(float3(0.0f), y - highThreshold);
    }

    const float3 delta = y - shortMean;
    shortMean = lerp(shortMean, y, shortWindowBlend);
    const float3 delta2 = y - shortMean;

    variance = lerp(variance, delta * delta2, shortWindowBlend * 0.5f);
    const float3 dev = sqrt(max(float3(1e-5f), variance));
    const float3 shortDiff = mean - shortMean;

    const float relativeDiff = dot(float3(0.299f, 0.587f, 0.114f), abs(shortDiff) / max(float3(1e-5f), dev));
    inconsistency = lerp(inconsistency, relativeDiff, 0.08f);

    const float varianceBasedBlendReduction =
        clamp(dot(float3(0.299f, 0.587f, 0.114f), 0.5f * shortMean / max(float3(1e-5f), dev)), 1.0f / 16.0f, 1.0f);

    float3 catchUpBlend =
        clamp(smoothstep(0.0f, 1.0f, relativeDiff * max(0.02f, inconsistency - 0.2f)), 1.0f / 256.0f, 1.0f);
    catchUpBlend *= vbbr;

    vbbr = lerp(vbbr, varianceBasedBlendReduction, 0.1f);
    mean = lerp(mean, y, saturate(catchUpBlend));

    data.shortTermMean = shortMean;
    data.varianceBasedBlendReduction = vbbr;
    data.variance = variance;
    data.inconsistency = inconsistency;

    return mean;
}

bool sample_coplanar_neighbor_irradiance(uint selfId, surfel_data self, out float3 outIrradiance)
{
    outIrradiance = float3(0.0f);

    const surfel_grid_header header = b_SurfelsGridHeader[0];
    const int3 cell = surfel_grid_find_cell(header, self.positionWS);

    if (!surfel_grid_has_cell(header, cell))
    {
        return false;
    }

    uint cellIndex;
    if (!surfel_find_grid_entry(b_SurfelsGridHashMap, header, cell, cellIndex))
    {
        return false;
    }

    const surfel_grid_cell gridCell = b_SurfelsGrid[cellIndex];
    const float maxInfluenceDistance2 = max(1e-6f, SURFEL_SHARING_SCALE2 * self.radius * self.radius);
    const float maxPlaneDistance = max(1e-4f, self.radius * 0.5f);

    float3 sum = float3(0.0f);
    float weightSum = 0.0f;

    for (surfel_grid_cell_iterator it = surfel_grid_cell_iterator_begin(gridCell);
        surfel_grid_cell_iterator_has_next(it);
        surfel_grid_cell_iterator_advance(it))
    {
        const uint neighborId = b_SurfelsGridData[it.index];
        if (neighborId == selfId)
        {
            continue;
        }

        const surfel_lighting_data neighborLight = b_InSurfelsLighting[neighborId];
        if (neighborLight.numSamples == 0u)
        {
            continue;
        }

        const surfel_data neighbor = b_SurfelsData[neighborId];
        const float cosAngle = dot(neighbor.normalWS, self.normalWS);
        if (cosAngle < 0.5f)
        {
            continue;
        }

        const float3 pToS = neighbor.positionWS - self.positionWS;
        const float distance2 = dot(pToS, pToS);
        const float distanceWeight = max(0.0f, 1.0f - distance2 * rcp(maxInfluenceDistance2));
        const float planeWeight = saturate(1.0f - abs(dot(pToS, self.normalWS)) * rcp(maxPlaneDistance));

        const float s = saturate(float(neighborLight.numSamples) * (1.0f / 32.0f));
        const float samplesWeight = s * s * (3.0f - 2.0f * s);
        const float weight = cosAngle * cosAngle * planeWeight * distanceWeight * samplesWeight;

        sum += weight * neighborLight.irradiance;
        weightSum += weight;
    }

    if (weightSum <= 1e-4f)
    {
        return false;
    }

    outIrradiance = sum / weightSum;
    return true;
}

[shader("compute")]
[numthreads(oblo.subgroup_size, 1, 1)]
void main(uint3 dispatchThreadId: SV_DispatchThreadID)
{
    const uint surfelId = calculate_global_invocation_index(dispatchThreadId, uint3(oblo.subgroup_size, 1u, 1u));

    if (surfelId >= c_PushConstants.maxSurfels)
    {
        return;
    }

    const surfel_data surfel = b_SurfelsData[surfelId];

    if (!surfel_data_is_alive(surfel))
    {
        b_OutSurfelsLighting[surfelId] = surfel_lighting_data_new();
        return;
    }

    const uint2 rayRange = b_SurfelRayRanges[surfelId];
    const uint numRays = rayRange.y;

    if (numRays == 0u)
    {
        b_OutSurfelsLighting[surfelId] = b_InSurfelsLighting[surfelId];
        return;
    }

    const uint linearInterpolationThreshold = 32u;
    const float shortWindowBlend = 0.08f;

    surfel_lighting_data result;
    const surfel_lighting_data lightData = b_InSurfelsLighting[surfelId];
    const uint newSamplesCount = lightData.numSamples + numRays;

    if (lightData.numSamples < linearInterpolationThreshold)
    {
        float logLumSum = 0.0f;

        for (uint i = 0u; i < numRays; ++i)
        {
            const float lum = max(0.0f, luminance(b_RayResults[rayRange.x + i].xyz));
            logLumSum += log(1.0f + lum);
        }

        const float geomMeanLum = exp(logLumSum / float(numRays)) - 1.0f;
        const float initialMaxLum = max(20.0f, geomMeanLum * 16.0f + 1.0f);

        float3 irradianceSum = float3(0.0f);
        float3 irradianceSqSum = float3(0.0f);

        for (uint i = 0u; i < numRays; ++i)
        {
            const float3 rayColor = clamp_firefly_by_luminance(b_RayResults[rayRange.x + i].xyz, initialMaxLum);
            irradianceSum += rayColor;
            irradianceSqSum += rayColor * rayColor;
        }

        const float invNumRays = 1.0f / float(numRays);
        const float3 batchMean = irradianceSum * invNumRays;
        const float3 batchVariance = max(float3(0.0f), irradianceSqSum * invNumRays - batchMean * batchMean);

        result.irradiance =
            (lightData.irradiance * float(lightData.numSamples) + irradianceSum) / float(newSamplesCount);

        if (lightData.numSamples == 0u)
        {
            float3 neighborIrradiance;
            if (sample_coplanar_neighbor_irradiance(surfelId, surfel, neighborIrradiance))
            {
                const float priorSamples = 32.0f;
                result.irradiance =
                    (neighborIrradiance * priorSamples + irradianceSum) / (priorSamples + float(numRays));
            }
        }

        surfel_light_estimator_data estimator = surfel_light_estimator_data_new();
        estimator.shortTermMean = result.irradiance;
        estimator.variance = batchVariance;
        estimator.varianceBasedBlendReduction = 1.0f;
        b_OutSurfelsLightEstimator[surfelId] = estimator;
    }
    else
    {
        surfel_light_estimator_data estimator = b_OutSurfelsLightEstimator[surfelId];
        float3 irradianceSum = float3(0.0f);

        for (uint i = 0u; i < numRays; ++i)
        {
            irradianceSum += b_RayResults[rayRange.x + i].xyz;
        }

        result.irradiance = multiscale_mean_estimator(irradianceSum / float(numRays),
            lightData.irradiance,
            estimator,
            shortWindowBlend);
        b_OutSurfelsLightEstimator[surfelId] = estimator;

        // World-space coplanar neighbor smoothing (essentially free: runs per surfel, double-buffered).
        float3 neighborIrradiance;
        if (sample_coplanar_neighbor_irradiance(surfelId, surfel, neighborIrradiance))
        {
            const float neighborSmoothBlend = 0.06f;
            result.irradiance = lerp(result.irradiance, neighborIrradiance, neighborSmoothBlend);
        }
    }

    result.numSamples = newSamplesCount;
    b_OutSurfelsLighting[surfelId] = result;
}
