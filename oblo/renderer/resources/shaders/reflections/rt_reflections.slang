import deferred.gbuffer;
import reflections.rt_common;
import renderer.alpha_mask;
import renderer.camera;
import renderer.geometry.ray;
import renderer.geometry.ray_cone;
import renderer.lights;
import renderer.material;
import renderer.nrd.nrd;
import renderer.quad;
import renderer.random.random;
import renderer.random.sampling;
import renderer.shading.pbr;
import renderer.shading.pbr_utility;
import renderer.utility.hash_map;
import surfels.contribution;
import surfels.surfel_data;
import visibility.visibility_buffer;

[[vk::binding(0, 0)]]
ConstantBuffer<light_config> b_LightConfig;
[[vk::binding(1, 0)]]
StructuredBuffer<light_data> b_LightData;
[[vk::binding(3, 0)]]
ConstantBuffer<skybox_settings> b_SkyboxSettings;

[[vk::binding(8, 0)]]
RaytracingAccelerationStructure u_SceneTLAS;

[[vk::binding(10, 0)]]
Texture2D<float> t_InDepthBuffer;
[[vk::binding(11, 0), vk::image_format("rgb10_a2")]]
RWTexture2D<float4> t_InGBuffer1;
[[vk::binding(17, 0), vk::image_format("rg32ui")]]
RWTexture2D<uint2> t_InVisibilityBuffer;
[[vk::binding(12, 0), vk::image_format("rgba16f")]]
RWTexture2D<float4> t_OutReflections;

[[vk::binding(16, 0)]]
ConstantBuffer<camera_buffer> b_CameraBuffer;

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
[[vk::binding(SURFEL_LAST_USAGE_BINDING, 0)]]
RWStructuredBuffer<uint> b_SurfelsLastUsage;

struct push_constants
{
    uint randomSeed;
    float rayBias;
    float maxDistance;
    float roughnessThreshold;
    uint frameIndex;
    float hitDistParamA;
    float hitDistParamB;
    float hitDistParamC;
};

[[vk::push_constant]]
push_constants c_PushConstants;

float3 shade_hit(float3 positionWS, float3 normalWS, float3 viewWS, pbr_material pbr, inout uint seed)
{
    const float bias = max(c_PushConstants.rayBias, 1e-3f);
    float3 reflected = pbr.emissive;

    reflected += rt_eval_direct_lighting_ris(u_SceneTLAS,
        b_LightConfig,
        b_LightData,
        positionWS,
        normalWS,
        viewWS,
        pbr,
        bias,
        seed);

    const float3 giContribution = surfel_calculate_contribution(positionWS,
        normalWS,
        SURFEL_SECONDARY_USAGE_PRIORITY_PENALTY,
        b_SurfelsData,
        b_SurfelsGrid,
        b_SurfelsGridHeader,
        b_SurfelsGridHashMap,
        b_SurfelsGridData,
        b_InSurfelsLighting,
        b_SurfelsLastUsage,
        false);

    reflected += giContribution * pbr_brdf_diffuse(normalWS, viewWS, normalWS, pbr);
    reflected += rt_metallic_surfel_fallback(normalWS, viewWS, pbr, giContribution);

    return reflected;
}

[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 groupId: SV_GroupID, uint groupIndex: SV_GroupIndex)
{
    const uint2 threadCoord = groupId.xy * 8u + quad_remap_lane_8x8(groupIndex);

    uint2 resolution;
    t_InDepthBuffer.GetDimensions(resolution.x, resolution.y);

#if HALF_RES != 0
    const uint2 blockOrigin = threadCoord * 2u;
    if (blockOrigin.x >= resolution.x || blockOrigin.y >= resolution.y)
    {
        return;
    }

    const uint2 screenPos = min(blockOrigin, resolution - 1u);
    const uint2 outputCoord = threadCoord;
#else
    const uint2 screenPos = threadCoord;
    if (screenPos.x >= resolution.x || screenPos.y >= resolution.y)
    {
        return;
    }
    const uint2 outputCoord = screenPos;
#endif

    float3 positionWS;
    if (!camera_reconstruct_world_position(b_CameraBuffer, t_InDepthBuffer, screenPos, resolution, positionWS))
    {
        t_OutReflections[outputCoord] = nrd_reblur_pack_radiance_and_norm_hit_dist(float3(0.0f), 0.0f, true);
        return;
    }

    gbuffer1 g1;
    gbuffer_unpack(g1, t_InGBuffer1[screenPos]);

    const float3 normalWS = normalize(g1.normal);
    // Trace the true base roughness; sharp clearcoat reflections are traced separately
    // in rt_coat_reflections so car paint and coated materials have true dual-lobe response.
    const float roughness = clamp(g1.roughness, 0.02f, 1.0f);
    const float3 viewWS = normalize(b_CameraBuffer.position - positionWS);

    const float viewZ = mul(b_CameraBuffer.view, float4(positionWS, 1.0f)).z;
    const float3 hitDistParams =
        float3(c_PushConstants.hitDistParamA, c_PushConstants.hitDistParamB, c_PushConstants.hitDistParamC);

    if (roughness > c_PushConstants.roughnessThreshold)
    {
        // Avoid leaking the unoccluded outdoor skybox onto rough indoor surfaces.
        // Return zero until rough specular falls back to an occluded radiance cache / probe.
        t_OutReflections[outputCoord] = nrd_reblur_pack_radiance_and_norm_hit_dist(float3(0.0f), 0.0f, true);
        return;
    }

    uint seed = random_seed(outputCoord.y * resolution.x + outputCoord.x,
        c_PushConstants.randomSeed ^ (c_PushConstants.frameIndex * 1664525u + 1013904223u));

    const float2 vndfRand = random_r2_2d(outputCoord, c_PushConstants.frameIndex);
    const float3 H = random_sample_ggx_vndf_normal(normalWS, viewWS, roughness, vndfRand);
    float3 reflectDir = reflect(-viewWS, H);

    if (dot(reflectDir, normalWS) <= 0.0f)
    {
        reflectDir = reflect(-viewWS, normalWS);
    }

    const float cameraDist = length(positionWS - b_CameraBuffer.position);
    const ray_cone primaryCone = ray_cone_primary(b_CameraBuffer, resolution);
    const float surfaceSpread = roughness * roughness * 0.5f;
    const ray_cone bounceCone = ray_cone_bounce(primaryCone, cameraDist, surfaceSpread);

    RayDesc rayDesc;
    rayDesc.Origin = positionWS + normalWS * c_PushConstants.rayBias;
    rayDesc.Direction = normalize(reflectDir);
    rayDesc.TMin = c_PushConstants.rayBias;
    rayDesc.TMax = c_PushConstants.maxDistance;

    RayQuery<RAY_FLAG_NONE> query;
    query.TraceRayInline(u_SceneTLAS, RAY_FLAG_NONE, 0xff, rayDesc);

    while (query.Proceed())
    {
        if (query.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE &&
            alpha_mask_accept_hit(query.CandidateInstanceID(),
                query.CandidatePrimitiveIndex(),
                query.CandidateTriangleBarycentrics(),
                2.0f))
        {
            query.CommitNonOpaqueTriangleHit();
        }
    }

    float3 radiance;
    float hitDist;

    if (query.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
    {
        hitDist = query.CommittedRayT();

        const rt_hit_triangle tri = rt_fetch_hit_triangle(query.CommittedInstanceID(),
            query.CommittedPrimitiveIndex(),
            query.CommittedTriangleBarycentrics(),
            query.CommittedObjectToWorld3x4(),
            query.CommittedWorldToObject3x4(),
            rayDesc.Direction);

        const ray_cone coneAtHit = ray_cone_propagate(bounceCone, hitDist);
        const float lodBase = ray_cone_compute_lod_base(coneAtHit,
            rayDesc.Direction,
            tri.surface.normalWS,
            tri.p0WS,
            tri.p1WS,
            tri.p2WS,
            tri.uv0,
            tri.uv1,
            tri.uv2);

        const pbr_material pbr = pbr_extract_parameters_lod(tri.surface.material, tri.surface.uv0, lodBase);
        radiance = shade_hit(tri.surface.positionWS, tri.surface.normalWS, -rayDesc.Direction, pbr, seed);
    }
    else
    {
        hitDist = c_PushConstants.maxDistance;
        radiance = rt_sample_skybox(b_SkyboxSettings, rayDesc.Direction);
    }

    const float normHitDist = nrd_reblur_get_norm_hit_dist(hitDist, viewZ, hitDistParams, roughness);
    t_OutReflections[outputCoord] = nrd_reblur_pack_radiance_and_norm_hit_dist(radiance, normHitDist, true);
}
