import renderer.constants;
import renderer.random.random;
import renderer.random.sampling;
import surfels.surfel_data;

[[vk::binding(11, 0)]] RaytracingAccelerationStructure u_SceneTLAS;
[[vk::binding(12, 0)]] StructuredBuffer<uint> b_TotalRayCount;
[[vk::binding(SURFEL_DATA_BINDING, 0)]] StructuredBuffer<surfel_data> b_SurfelsData;
[[vk::binding(SURFEL_LIGHTING_DATA_IN_BINDING, 0)]] StructuredBuffer<surfel_lighting_data> b_InSurfelsLighting;
[[vk::binding(SURFEL_LIGHTING_DATA_OUT_BINDING, 0)]] RWStructuredBuffer<surfel_lighting_data> b_OutSurfelsLighting;
[[vk::binding(SURFEL_LIGHT_ESTIMATOR_DATA_BINDING, 0)]] RWStructuredBuffer<surfel_light_estimator_data> b_OutSurfelsLightEstimator;

#ifdef SURFEL_METRICS_ENABLED
[[vk::binding(SURFEL_METRICS_BINDING, 0)]] RWStructuredBuffer<surfel_metrics> b_SurfelsMetrics;
#endif

struct push_constants
{
    uint maxRayPaths;
    uint randomSeed;
    float giMultiplier;
};

[[vk::push_constant]] push_constants c_PushConstants;

struct color_payload
{
    float3 hitColor;
    float coneWidth;
    float coneSpreadAngle;
};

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

    float3 catchUpBlend = clamp(smoothstep(0.0f, 1.0f, relativeDiff * max(0.02f, inconsistency - 0.2f)), 1.0f / 256.0f, 1.0f);
    catchUpBlend *= vbbr;

    vbbr = lerp(vbbr, varianceBasedBlendReduction, 0.1f);
    mean = lerp(mean, y, saturate(catchUpBlend));

    data.shortTermMean = shortMean;
    data.varianceBasedBlendReduction = vbbr;
    data.variance = variance;
    data.inconsistency = inconsistency;

    return mean;
}

[shader("raygeneration")]
void main()
{
    const uint surfelId = DispatchRaysIndex().x;
    const surfel_data surfel = b_SurfelsData[surfelId];

    if (!surfel_data_is_alive(surfel))
    {
        b_OutSurfelsLighting[surfelId] = surfel_lighting_data_new();
        return;
    }

    uint seed = random_seed(c_PushConstants.randomSeed, surfelId);
    uint numRays = surfel.requestedRays;
    const uint totalRayCount = b_TotalRayCount[0];

    if (totalRayCount > c_PushConstants.maxRayPaths && totalRayCount > 0u)
    {
        const float numRaysFloat = float(numRays * c_PushConstants.maxRayPaths) / float(totalRayCount);
        const bool extraRay = random_uniform_1d(seed) < frac(numRaysFloat);
        numRays = uint(numRaysFloat) + (extraRay ? 1u : 0u);
    }

    if (numRays == 0u)
    {
        b_OutSurfelsLighting[surfelId] = b_InSurfelsLighting[surfelId];
        return;
    }

#ifdef SURFEL_METRICS_ENABLED
    InterlockedAdd(b_SurfelsMetrics[0].primaryRayCasts, numRays);
#endif

    float3 irradianceSum = float3(0.0f);

    const float surfelConeSpread = clamp(sqrt(2.0f * FLOAT_PI / max(float(numRays), 1.0f)), 0.15f, 0.75f);

    for (uint i = 0u; i < numRays; ++i)
    {
        RayDesc ray;
        ray.Origin = surfel.positionWS;
        ray.Direction = random_sample_cosine_hemisphere(surfel.normalWS, random_uniform_2d(seed));
        ray.TMin = 1e-2f;
        ray.TMax = 1e6f;

        color_payload payload;
        payload.hitColor = float3(0.0f);
        payload.coneWidth = 0.0f;
        payload.coneSpreadAngle = surfelConeSpread;

        TraceRay(u_SceneTLAS, RAY_FLAG_FORCE_OPAQUE, 0xff, 0, 0, 0, ray, payload);
        irradianceSum += c_PushConstants.giMultiplier * payload.hitColor;
    }

    const uint linearInterpolationThreshold = 32u;
    const float shortWindowBlend = 0.08f;

    surfel_lighting_data result;
    const surfel_lighting_data lightData = b_InSurfelsLighting[surfelId];
    const uint newSamplesCount = lightData.numSamples + numRays;

    if (lightData.numSamples < linearInterpolationThreshold)
    {
        result.irradiance = (lightData.irradiance * float(lightData.numSamples) + irradianceSum) / float(newSamplesCount);

        surfel_light_estimator_data estimator = surfel_light_estimator_data_new();
        estimator.shortTermMean = result.irradiance;
        estimator.varianceBasedBlendReduction = 1.0f;
        b_OutSurfelsLightEstimator[surfelId] = estimator;
    }
    else
    {
        surfel_light_estimator_data estimator = b_OutSurfelsLightEstimator[surfelId];
        result.irradiance = multiscale_mean_estimator(irradianceSum / float(numRays), lightData.irradiance, estimator, shortWindowBlend);
        b_OutSurfelsLightEstimator[surfelId] = estimator;
    }

    result.numSamples = newSamplesCount;
    b_OutSurfelsLighting[surfelId] = result;
}
