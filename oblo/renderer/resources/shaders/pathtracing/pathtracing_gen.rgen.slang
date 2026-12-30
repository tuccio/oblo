import pathtracing.pathtracing;
import renderer.camera;
import renderer.geometry.ray_cone;
import renderer.nrd.nrd;
import renderer.random.random;

[[vk::binding(16, 0)]]
ConstantBuffer<camera_buffer> b_CameraBuffer;
[[vk::binding(11, 0)]]
RaytracingAccelerationStructure u_SceneTLAS;

[[vk::binding(20, 0)]]
[[vk::image_format("rgba16f")]]
RWTexture2D<float4> t_OutDiffRadianceHitDist;
[[vk::binding(21, 0)]]
[[vk::image_format("rgba16f")]]
RWTexture2D<float4> t_OutAlbedo;
[[vk::binding(22, 0)]]
[[vk::image_format("rgba16f")]]
RWTexture2D<float4> t_OutEmissive;
[[vk::binding(23, 0)]]
[[vk::image_format("r32f")]]
RWTexture2D<float> t_OutViewZ;
[[vk::binding(24, 0)]]
[[vk::image_format("rgb10_a2")]]
RWTexture2D<float4> t_OutNormalRoughness;
[[vk::binding(25, 0)]]
[[vk::image_format("rgba16f")]]
RWTexture2D<float4> t_OutSpecRadianceHitDist;

struct push_constants
{
    uint randomSeed;
};

[[vk::push_constant]]
push_constants c_PushConstants;

static const uint g_SamplesPerPixel = 1u;
static const uint g_MaxBounces = 8u;
static const float g_HitDistNormRange = 10.0f;
static const float3 g_HitDistParams = float3(10.0f, 0.0f, 1.0f);

[shader("raygeneration")]
void main()
{
    const uint2 launchId = DispatchRaysIndex().xy;
    const uint2 launchSize = DispatchRaysDimensions().xy;
    const float2 positionNDC = screen_to_ndc(launchId, launchSize);

    pathtracing_payload payload;
    payload.seed = random_seed(c_PushConstants.randomSeed, launchId.x + launchId.y * launchSize.x);

    float3 accumulatedDiffRadiance = float3(0.0f);
    float3 accumulatedSpecRadiance = float3(0.0f);
    float3 primaryAlbedo = float3(0.0f);
    float3 primaryEmissive = float3(0.0f);
    float3 primaryPositionWS = float3(0.0f);
    float3 primaryNormalWS = float3(0.0f);
    float primaryRoughness = 1.0f;
    bool primaryHit = false;
    float accumulatedDiffHitDist = 0.0f;
    float accumulatedSpecHitDist = 0.0f;

    for (uint sampleIdx = 0u; sampleIdx < g_SamplesPerPixel; ++sampleIdx)
    {
        payload.diffRadiance = float3(0.0f);
        payload.specRadiance = float3(0.0f);
        payload.throughput = float3(1.0f);
        payload.primaryAlbedo = float3(0.0f);
        payload.primaryEmissive = float3(0.0f);
        payload.primaryPositionWS = float3(0.0f);
        payload.primaryNormalWS = float3(0.0f);
        payload.primaryRoughness = 1.0f;
        payload.primaryHit = false;
        payload.primaryIsSpecular = false;
        const ray_cone primaryCone = ray_cone_primary(b_CameraBuffer, launchSize);
        payload.origin = b_CameraBuffer.position;
        payload.direction = camera_ray_direction(b_CameraBuffer, positionNDC);
        payload.coneWidth = primaryCone.width;
        payload.coneSpreadAngle = primaryCone.spreadAngle;
        payload.diffHitDistance = g_HitDistNormRange;
        payload.specHitDistance = g_HitDistNormRange;
        payload.opaqueBounces = 0u;
        payload.done = false;

        for (uint depth = 0u; depth < g_MaxBounces; ++depth)
        {
            payload.depth = depth;

            RayDesc ray;
            ray.Origin = payload.origin;
            ray.Direction = payload.direction;
            ray.TMin = 1e-4f;
            ray.TMax = 1e6f;

            TraceRay(u_SceneTLAS, RAY_FLAG_NONE, 0xff, 0, 0, 0, ray, payload);

            if (payload.done)
            {
                break;
            }
        }

        accumulatedDiffRadiance += payload.diffRadiance;
        accumulatedSpecRadiance += payload.specRadiance;
        accumulatedDiffHitDist += payload.diffHitDistance;
        accumulatedSpecHitDist += payload.specHitDistance;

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
    const float3 diffRadianceAvg = accumulatedDiffRadiance * invSamples;
    const float3 specRadianceAvg = accumulatedSpecRadiance * invSamples;
    const float diffHitDistAvg = accumulatedDiffHitDist * invSamples;
    const float specHitDistAvg = accumulatedSpecHitDist * invSamples;

    t_OutEmissive[launchId] = float4(primaryEmissive, 1.0f);

    if (primaryHit)
    {
        t_OutAlbedo[launchId] = float4(primaryAlbedo, 1.0f);
        const float viewZ = mul(b_CameraBuffer.view, float4(primaryPositionWS, 1.0f)).z;
        const float normDiffHitDist = nrd_reblur_get_norm_hit_dist(diffHitDistAvg, viewZ, g_HitDistParams, 1.0f);
        const float normSpecHitDist =
            nrd_reblur_get_norm_hit_dist(specHitDistAvg, viewZ, g_HitDistParams, primaryRoughness);

        t_OutDiffRadianceHitDist[launchId] =
            nrd_reblur_pack_radiance_and_norm_hit_dist(diffRadianceAvg, normDiffHitDist, true);
        t_OutSpecRadianceHitDist[launchId] =
            nrd_reblur_pack_radiance_and_norm_hit_dist(specRadianceAvg, normSpecHitDist, true);
        t_OutViewZ[launchId] = viewZ;
        t_OutNormalRoughness[launchId] =
            nrd_pack_normal_and_roughness(primaryNormalWS, primaryRoughness, NRD_MATERIAL_ID_PBR_OPAQUE);
    }
    else
    {
        t_OutAlbedo[launchId] = float4(0.0f);
        t_OutDiffRadianceHitDist[launchId] = nrd_reblur_pack_radiance_and_norm_hit_dist(float3(0.0f), 0.0f, true);
        t_OutSpecRadianceHitDist[launchId] = nrd_reblur_pack_radiance_and_norm_hit_dist(float3(0.0f), 0.0f, true);
        t_OutViewZ[launchId] = -NRD_FP16_MAX_VALUE;
        t_OutNormalRoughness[launchId] = float4(0.0f);
    }
}
