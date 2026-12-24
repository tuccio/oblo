import renderer.constants;
import renderer.random.random;
import renderer.random.sampling;
import surfels.surfel_data;

[[vk::binding(11, 0)]]
RaytracingAccelerationStructure u_SceneTLAS;
[[vk::binding(SURFEL_DATA_BINDING, 0)]]
StructuredBuffer<surfel_data> b_SurfelsData;
[[vk::binding(SURFEL_RAY_COUNTER_BINDING, 0)]]
StructuredBuffer<uint> b_RayCounter;
[[vk::binding(SURFEL_RAY_TO_SURFEL_BINDING, 0)]]
StructuredBuffer<uint> b_RayToSurfel;
[[vk::binding(SURFEL_RAY_RANGES_BINDING, 0)]]
StructuredBuffer<uint2> b_SurfelRayRanges;
[[vk::binding(SURFEL_RAY_RESULTS_BINDING, 0)]]
RWStructuredBuffer<float4> b_RayResults;

struct push_constants
{
    uint randomSeed;
    float giMultiplier;
    uint maxRayPaths;
};

[[vk::push_constant]]
push_constants c_PushConstants;

struct color_payload
{
    float3 hitColor;
    float coneWidth;
    float coneSpreadAngle;
};

[shader("raygeneration")]
void main()
{
    const uint rayId = DispatchRaysIndex().x;

    if (rayId >= c_PushConstants.maxRayPaths || rayId >= b_RayCounter[0])
    {
        return;
    }

    const uint surfelId = b_RayToSurfel[rayId];
    const surfel_data surfel = b_SurfelsData[surfelId];
    const uint numRays = b_SurfelRayRanges[surfelId].y;

    uint seed = random_seed(c_PushConstants.randomSeed, rayId);
    const float surfelConeSpread = clamp(sqrt(2.0f * FLOAT_PI / max(float(numRays), 1.0f)), 0.15f, 0.75f);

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

    // Cosine-weighted hemisphere sampling has pdf = cos(theta) / pi, so multiply by pi to store true irradiance E.
    b_RayResults[rayId] = float4(c_PushConstants.giMultiplier * FLOAT_PI * payload.hitColor, 0.0f);
}
