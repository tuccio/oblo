import renderer.config;
import renderer.utility.compute_utility;
import surfels.surfel_data;

[[vk::binding(SURFEL_DATA_BINDING, 0)]]
StructuredBuffer<surfel_data> b_SurfelsData;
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
        clamp(dot(float3(0.299f, 0.587f, 0.114f), 0.5f * shortMean / max(float3(1e-5f), dev)), 1.0f / 32.0f, 1.0f);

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

    float3 irradianceSum = float3(0.0f);

    for (uint i = 0u; i < numRays; ++i)
    {
        irradianceSum += b_RayResults[rayRange.x + i].xyz;
    }

    const uint linearInterpolationThreshold = 32u;
    const float shortWindowBlend = 0.08f;

    surfel_lighting_data result;
    const surfel_lighting_data lightData = b_InSurfelsLighting[surfelId];
    const uint newSamplesCount = lightData.numSamples + numRays;

    if (lightData.numSamples < linearInterpolationThreshold)
    {
        result.irradiance =
            (lightData.irradiance * float(lightData.numSamples) + irradianceSum) / float(newSamplesCount);

        surfel_light_estimator_data estimator = surfel_light_estimator_data_new();
        estimator.shortTermMean = result.irradiance;
        estimator.varianceBasedBlendReduction = 1.0f;
        b_OutSurfelsLightEstimator[surfelId] = estimator;
    }
    else
    {
        surfel_light_estimator_data estimator = b_OutSurfelsLightEstimator[surfelId];
        result.irradiance = multiscale_mean_estimator(irradianceSum / float(numRays),
            lightData.irradiance,
            estimator,
            shortWindowBlend);
        b_OutSurfelsLightEstimator[surfelId] = estimator;
    }

    result.numSamples = newSamplesCount;
    b_OutSurfelsLighting[surfelId] = result;
}
