import renderer.camera;
import renderer.lights;
import renderer.math;
import renderer.nrd.nrd;
import renderer.quad;
import renderer.random.random;
import renderer.random.sampling;

[[vk::binding(11, 0)]]
RaytracingAccelerationStructure u_SceneTLAS;

[[vk::binding(12, 0)]]
Texture2D<float> t_InDepthBuffer;
[[vk::binding(13, 0)]]
[[vk::image_format("r8")]]
RWTexture2D<float> t_OutShadow;
[[vk::binding(14, 0)]]
[[vk::image_format("r16f")]]
RWTexture2D<float> t_OutPenumbra;

[[vk::binding(15, 0)]]
StructuredBuffer<light_data> b_LightData;
[[vk::binding(16, 0)]]
ConstantBuffer<camera_buffer> b_CameraBuffer;
[[vk::binding(17, 0)]]
Texture2D<float4> t_InNormalRoughness;

struct push_constants
{
    uint randomSeed;
    uint lightIndex;
    float punctualLightRadius;
    float maxDistance;
    uint frameIndex;
};

[[vk::push_constant]]
push_constants c_PushConstants;

void compute_shadow_ray<let Type : light_type, let Hard : bool>(light_data light,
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
        tMax = c_PushConstants.maxDistance > 0.0f ? c_PushConstants.maxDistance : 1e6f;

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

void write_shadow_output(uint2 blockOrigin, uint2 launchSize, float visibility, float penumbra)
{
    if (HALF_RES != 0)
    {
        [unroll]
        for (uint dy = 0u; dy < 2u; ++dy)
        {
            [unroll]
            for (uint dx = 0u; dx < 2u; ++dx)
            {
                const uint2 p = blockOrigin + uint2(dx, dy);
                if (p.x < launchSize.x && p.y < launchSize.y)
                {
                    t_OutShadow[p] = visibility;
                    t_OutPenumbra[p] = penumbra;
                }
            }
        }
    }
    else
    {
        t_OutShadow[blockOrigin] = visibility;
        t_OutPenumbra[blockOrigin] = penumbra;
    }
}

[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 groupId: SV_GroupID, uint groupIndex: SV_GroupIndex)
{
    const uint2 threadCoord = groupId.xy * 8u + quad_remap_lane_8x8(groupIndex);

    uint2 launchSize;
    t_InDepthBuffer.GetDimensions(launchSize.x, launchSize.y);

    const uint2 blockOrigin = (HALF_RES != 0) ? threadCoord * 2u : threadCoord;

    if (blockOrigin.x >= launchSize.x || blockOrigin.y >= launchSize.y)
    {
        return;
    }

    const uint2 jitterOffset = (HALF_RES != 0)
        ? uint2(c_PushConstants.frameIndex & 1u, (c_PushConstants.frameIndex >> 1u) & 1u)
        : uint2(0u, 0u);
    const uint2 launchId = min(blockOrigin + jitterOffset, launchSize - 1u);

    const float depth = t_InDepthBuffer.Load(int3(launchId, 0));

    if (camera_depth_no_hit(depth))
    {
        write_shadow_output(blockOrigin, launchSize, 1.0f, nrd_pack_penumbra(NRD_FP16_MAX_VALUE, 0.0f));
        return;
    }

    const float2 positionNDC = screen_to_ndc(launchId, launchSize);
    const float3 positionWS = camera_unproject_world_space(b_CameraBuffer, positionNDC, depth);

    const light_data light = b_LightData[c_PushConstants.lightIndex];
    const float3 origin = positionWS;

    const float3 normalWS = nrd_unpack_normal_and_roughness(t_InNormalRoughness.Load(int3(launchId, 0))).xyz;
    const float3 toLight =
        light_type(SHADOW_TYPE) == light_type.directional ? -light.direction : (light.position - origin);

    if (dot(normalWS, toLight) <= 0.0f)
    {
        write_shadow_output(blockOrigin, launchSize, 0.0f, nrd_pack_penumbra(0.0f, 0.0f));
        return;
    }

    uint seed = random_seed(launchId.y * launchSize.x + launchId.x, c_PushConstants.randomSeed);

    const float tMin = light.shadowBias;

    float3 direction;
    float tMax;
    float tanAngularRadius;

    compute_shadow_ray<light_type(SHADOW_TYPE), (SHADOW_HARD != 0)>(light,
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

    static const uint c_ShadowRayFlags = RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_SKIP_CLOSEST_HIT_SHADER |
        ((SHADOW_HARD != 0) ? RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH : 0u);

    RayQuery<c_ShadowRayFlags> query;
    query.TraceRayInline(u_SceneTLAS, RAY_FLAG_NONE, 0xff, ray);
    query.Proceed();

    const bool isHit = query.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
    const float visibility = isHit ? 0.0f : 1.0f;
    const float hitDistance = isHit ? query.CommittedRayT() : NRD_FP16_MAX_VALUE;
    const float penumbra = nrd_pack_penumbra(hitDistance, tanAngularRadius);

    write_shadow_output(blockOrigin, launchSize, visibility, penumbra);
}
