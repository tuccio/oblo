#include "renderer/camera.slang"
#include "renderer/lights.slang"
#include "renderer/math.slang"
#include "renderer/nrd/nrd.slang"
#include "renderer/random/random.slang"
#include "renderer/random/sampling.slang"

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

#if SHADOW_TYPE == OBLO_LIGHT_TYPE_DIRECTIONAL
    const float farAway = 10000.0f;
    const float3 L = -light.direction;
    const float3 offset = L * farAway;
    const float tMax = 1e6f;
#endif

    const float3 origin = positionWS;

#if SHADOW_TYPE == OBLO_LIGHT_TYPE_DIRECTIONAL
    #if SHADOW_HARD
    const float3 direction = L;
    #else
    const float2 rand = random_uniform_2d(seed);
    const float3 target = random_sample_uniform_disk(c_PushConstants.punctualLightRadius, L, rand) + offset;
    const float3 direction = normalize(target - origin);
    #endif
#elif SHADOW_TYPE == OBLO_LIGHT_TYPE_POINT || SHADOW_TYPE == OBLO_LIGHT_TYPE_SPOT
    const float2 rand = random_uniform_2d(seed);
    #if SHADOW_HARD
    const float3 target = light.position;
    #else
    const float3 target =
        random_sample_uniform_disk(c_PushConstants.punctualLightRadius, light.direction, rand) + light.position;
    #endif
    const float3 weightedDir = target - origin;
    const float3 direction = normalize(weightedDir);
    const float tMax = length(weightedDir);
#endif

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

#if SHADOW_HARD
    const float tanAngularRadius = 0.0f;
#elif SHADOW_TYPE == OBLO_LIGHT_TYPE_DIRECTIONAL
    const float tanAngularRadius = c_PushConstants.punctualLightRadius / farAway;
#else
    const float tanAngularRadius = c_PushConstants.punctualLightRadius / max(tMax, 1e-4f);
#endif

    const float penumbra =
        SIGMA_FrontEnd_PackPenumbra(payload.hitDistance < 0.0f ? NRD_FP16_MAX : payload.hitDistance, tanAngularRadius);

    t_OutShadow[launchId] = visibility;
    t_OutPenumbra[launchId] = penumbra;
}
