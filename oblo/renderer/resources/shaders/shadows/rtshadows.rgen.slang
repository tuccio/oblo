import renderer.camera;
import renderer.lights;
import renderer.math;
import renderer.nrd.nrd;
import renderer.random.random;
import renderer.random.sampling;

[[vk::binding(11, 0)]] RaytracingAccelerationStructure u_SceneTLAS;

[[vk::binding(12, 0)]] Texture2D<float> t_InDepthBuffer;
[[vk::binding(13, 0)]] [[vk::image_format("r8")]] RWTexture2D<float> t_OutShadow;
[[vk::binding(14, 0)]] [[vk::image_format("r16f")]] RWTexture2D<float> t_OutPenumbra;

[[vk::binding(15, 0)]] StructuredBuffer<light_data> b_LightData;
[[vk::binding(16, 0)]] ConstantBuffer<camera_buffer> b_CameraBuffer;

struct push_constants
{
    uint randomSeed;
    uint lightIndex;
    float punctualLightRadius;
};

[[vk::push_constant]] push_constants c_PushConstants;

struct shadow_payload
{
    float hitDistance;
};

uint linearize_launch_id()
{
    const uint3 id = DispatchRaysIndex();
    const uint3 size = DispatchRaysDimensions();
    return id.y * size.x + id.x;
}

void compute_shadow_ray<let Type : light_type, let Hard : bool>(
    light_data light,
    float3 origin,
    float punctualLightRadius,
    inout uint seed,
    out float3 direction,
    out float tMax,
    out float tanAngularRadius)
{
    if (Type == light_type.directional)
    {
        const float farAway = 10000.0f;
        const float3 L = -light.direction;
        tMax = 1e6f;

        if (Hard)
        {
            direction = L;
            tanAngularRadius = 0.0f;
        }
        else
        {
            const float2 rand = random_uniform_2d(seed);
            const float3 target = random_sample_uniform_disk(punctualLightRadius, L, rand) + L * farAway;
            direction = normalize(target - origin);
            tanAngularRadius = punctualLightRadius / farAway;
        }
    }
    else
    {
        float3 target;

        if (Hard)
        {
            target = light.position;
        }
        else
        {
            const float2 rand = random_uniform_2d(seed);
            target = random_sample_uniform_disk(punctualLightRadius, light.direction, rand) + light.position;
        }

        const float3 weightedDir = target - origin;
        direction = normalize(weightedDir);
        tMax = length(weightedDir);
        tanAngularRadius = Hard ? 0.0f : punctualLightRadius / max(tMax, 1e-4f);
    }
}

[shader("raygeneration")]
void main()
{
    const uint2 launchId = DispatchRaysIndex().xy;
    const uint2 launchSize = DispatchRaysDimensions().xy;

    uint seed = random_seed(linearize_launch_id(), c_PushConstants.randomSeed);

    const float depth = t_InDepthBuffer.Load(int3(launchId, 0));

    const float2 positionNDC = screen_to_ndc(launchId, launchSize);
    const float3 positionWS = camera_unproject_world_space(b_CameraBuffer, positionNDC, depth);

    const light_data light = b_LightData[c_PushConstants.lightIndex];

    const float tMin = light.shadowBias;
    const float3 origin = positionWS;

    float3 direction;
    float tMax;
    float tanAngularRadius;

    compute_shadow_ray<light_type(SHADOW_TYPE), (SHADOW_HARD != 0)>(
        light,
        origin,
        c_PushConstants.punctualLightRadius,
        seed,
        direction,
        tMax,
        tanAngularRadius);

    RayDesc ray;
    ray.Origin = origin;
    ray.TMin = tMin;
    ray.Direction = direction;
    ray.TMax = tMax;

    shadow_payload payload;
    payload.hitDistance = -1.0f;

    TraceRay(
        u_SceneTLAS,
        RAY_FLAG_NONE,
        0xff,
        0,
        0,
        0,
        ray,
        payload);

    const float visibility = payload.hitDistance < 0.0f ? 1.0f : 0.0f;
    const float penumbra =
        nrd_pack_penumbra(payload.hitDistance < 0.0f ? NRD_FP16_MAX_VALUE : payload.hitDistance, tanAngularRadius);

    t_OutShadow[launchId] = visibility;
    t_OutPenumbra[launchId] = penumbra;
}
