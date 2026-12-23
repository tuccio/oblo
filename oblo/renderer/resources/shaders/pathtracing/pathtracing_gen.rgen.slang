import pathtracing.pathtracing;
import renderer.camera;
import renderer.geometry.ray_cone;
import renderer.nrd.nrd;
import renderer.random.random;

[[vk::binding(16, 0)]] ConstantBuffer<camera_buffer> b_CameraBuffer;
[[vk::binding(11, 0)]] RaytracingAccelerationStructure u_SceneTLAS;

[[vk::binding(20, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> t_OutRadianceHitDist;
[[vk::binding(21, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> t_OutAlbedo;
[[vk::binding(22, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> t_OutEmissive;
[[vk::binding(23, 0)]] [[vk::image_format("r32f")]] RWTexture2D<float> t_OutViewZ;
[[vk::binding(24, 0)]] [[vk::image_format("rgb10_a2")]] RWTexture2D<float4> t_OutNormalRoughness;

struct push_constants
{
    uint randomSeed;
};

[[vk::push_constant]] push_constants c_PushConstants;

static const uint g_SamplesPerPixel = 2u;
static const uint g_MaxBounces = 4u;
static const float g_HitDistNormRange = 10.0f;

[shader("raygeneration")]
void main()
{
    const uint2 launchId = DispatchRaysIndex().xy;
    const uint2 launchSize = DispatchRaysDimensions().xy;
    const float2 positionNDC = screen_to_ndc(launchId, launchSize);

    pathtracing_payload payload;
    payload.seed = random_seed(c_PushConstants.randomSeed, launchId.x + launchId.y * launchSize.x);

    float3 accumulatedRadiance = float3(0.0f);
    float3 primaryAlbedo = float3(0.0f);
    float3 primaryEmissive = float3(0.0f);
    float3 primaryPositionWS = float3(0.0f);
    float3 primaryNormalWS = float3(0.0f);
    float primaryRoughness = 1.0f;
    bool primaryHit = false;
    float accumulatedHitDist = 0.0f;

    for (uint sampleIdx = 0u; sampleIdx < g_SamplesPerPixel; ++sampleIdx)
    {
        payload.radiance = float3(0.0f);
        payload.throughput = float3(1.0f);
        payload.primaryAlbedo = float3(0.0f);
        payload.primaryEmissive = float3(0.0f);
        payload.primaryPositionWS = float3(0.0f);
        payload.primaryNormalWS = float3(0.0f);
        payload.primaryRoughness = 1.0f;
        payload.primaryHit = false;
        const ray_cone primaryCone = ray_cone_primary(b_CameraBuffer, launchSize);
        payload.origin = b_CameraBuffer.position;
        payload.direction = camera_ray_direction(b_CameraBuffer, positionNDC);
        payload.coneWidth = primaryCone.width;
        payload.coneSpreadAngle = primaryCone.spreadAngle;
        payload.hitDistance = g_HitDistNormRange;
        payload.done = false;

        for (uint depth = 0u; depth < g_MaxBounces; ++depth)
        {
            payload.depth = depth;

            RayDesc ray;
            ray.Origin = payload.origin;
            ray.Direction = payload.direction;
            ray.TMin = 1e-2f;
            ray.TMax = 1e6f;

            TraceRay(u_SceneTLAS, RAY_FLAG_FORCE_OPAQUE, 0xff, 0, 0, 0, ray, payload);

            if (payload.done)
            {
                break;
            }
        }

        accumulatedRadiance += payload.radiance;
        accumulatedHitDist += payload.hitDistance;

        if (sampleIdx == 0u)
        {
            primaryAlbedo = payload.primaryAlbedo;
            primaryEmissive = payload.primaryEmissive;
            primaryPositionWS = payload.primaryPositionWS;
            primaryNormalWS = payload.primaryNormalWS;
            primaryRoughness = payload.primaryRoughness;
            primaryHit = payload.primaryHit;
        }
    }

    const float invSamples = 1.0f / float(g_SamplesPerPixel);
    const float3 radianceAvg = accumulatedRadiance * invSamples;
    const float normHitDist = clamp((accumulatedHitDist * invSamples) / g_HitDistNormRange, 0.0f, 1.0f);

    t_OutRadianceHitDist[launchId] = nrd_reblur_pack_radiance_and_norm_hit_dist(radianceAvg, normHitDist, false);
    t_OutAlbedo[launchId] = float4(primaryAlbedo, 1.0f);
    t_OutEmissive[launchId] = float4(primaryEmissive, 1.0f);

    if (primaryHit)
    {
        const float viewZ = mul(b_CameraBuffer.view, float4(primaryPositionWS, 1.0f)).z;
        t_OutViewZ[launchId] = viewZ;
        t_OutNormalRoughness[launchId] =
            nrd_pack_normal_and_roughness(primaryNormalWS, primaryRoughness, NRD_MATERIAL_ID_PBR_OPAQUE);
    }
    else
    {
        t_OutViewZ[launchId] = -NRD_FP16_MAX_VALUE;
        t_OutNormalRoughness[launchId] = float4(0.0f);
    }
}
