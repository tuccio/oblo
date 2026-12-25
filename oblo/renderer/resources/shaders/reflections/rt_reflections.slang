import deferred.gbuffer;
import renderer.alpha_mask;
import renderer.camera;
import renderer.geometry.barycentric;
import renderer.geometry.ray;
import renderer.geometry.ray_cone;
import renderer.instance_id;
import renderer.instances;
import renderer.lights;
import renderer.material;
import renderer.meshes.mesh_attributes;
import renderer.meshes.mesh_handle;
import renderer.meshes.mesh_indices_rt;
import renderer.meshes.mesh_table;
import renderer.nrd.nrd;
import renderer.quad;
import renderer.random.random;
import renderer.random.sampling;
import renderer.shading.pbr;
import renderer.shading.pbr_utility;
import renderer.textures;
import renderer.utility.hash_map;
import skybox.skybox_utility;
import surfels.contribution;
import surfels.surfel_data;
import visibility.visibility_buffer;

struct skybox_settings
{
    float3 g_SkyboxMultiplier;
    uint g_SkyboxTexture;
};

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

float3 sample_skybox(float3 dir)
{
    const float2 uv = skybox_uv_from_ray_direction(dir);
    return texture_sample_2d_lod(b_SkyboxSettings.g_SkyboxTexture, sampler_id.linear_repeat, uv, 0.0f).xyz *
        b_SkyboxSettings.g_SkyboxMultiplier;
}

bool trace_shadow_ray(float3 origin, float3 normalWS, float3 L, float tMax)
{
    const float bias = max(c_PushConstants.rayBias, 1e-3f);
    RayDesc shadowRay;
    shadowRay.Origin = origin + normalWS * bias;
    shadowRay.Direction = L;
    shadowRay.TMin = bias;
    shadowRay.TMax = tMax;

    RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_SKIP_CLOSEST_HIT_SHADER>
        shadowQuery;
    shadowQuery.TraceRayInline(u_SceneTLAS, RAY_FLAG_NONE, 0xff, shadowRay);
    shadowQuery.Proceed();

    return shadowQuery.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
}

float3 shade_hit(float3 positionWS,
    float3 normalWS,
    float3 viewWS,
    pbr_material pbr,
    inout uint seed)
{
    float3 reflected = pbr.emissive;

    // Directional lights are evaluated deterministically (always shadowed) to avoid mirror flicker.
    // Punctual lights use 1-sample RIS (Talbot et al. 2005) so cost is 1 shadow ray regardless of light count.
    float risWeightSum = 0.0f;
    float risChosenWeight = 0.0f;
    float3 risChosenRadiance = float3(0.0f);
    float3 risChosenL = float3(0.0f);
    float risChosenMaxDist = 0.0f;

    for (uint lightIndex = 0u; lightIndex < b_LightConfig.lightsCount; ++lightIndex)
    {
        const light_data light = b_LightData[lightIndex];
        float3 L;
        const float3 contribution = light_contribution(light, positionWS, L);

        if (dot(normalWS, L) <= 0.0f || max(max(contribution.x, contribution.y), contribution.z) <= 0.0f)
        {
            continue;
        }

        const float3 unshadowed = contribution * pbr_brdf_diffuse(normalWS, viewWS, L, pbr);

        if (light.type == uint(light_type.directional))
        {
            if (!trace_shadow_ray(positionWS, normalWS, L, 1e6f))
            {
                reflected += unshadowed;
            }
        }
        else
        {
            const float w = dot(unshadowed, float3(0.2126f, 0.7152f, 0.0722f));
            if (w <= 0.0f)
            {
                continue;
            }

            risWeightSum += w;
            if (random_uniform_1d(seed) * risWeightSum < w)
            {
                risChosenWeight = w;
                risChosenRadiance = unshadowed;
                risChosenL = L;
                risChosenMaxDist = length(light.position - positionWS);
            }
        }
    }

    if (risChosenWeight > 0.0f && !trace_shadow_ray(positionWS, normalWS, risChosenL, risChosenMaxDist))
    {
        reflected += risChosenRadiance * (risWeightSum / risChosenWeight);
    }

    const float3 giContribution = surfel_calculate_contribution(positionWS,
        normalWS,
        SURFEL_SECONDARY_USAGE_PRIORITY_PENALTY,
        b_SurfelsData,
        b_SurfelsGrid,
        b_SurfelsGridHeader,
        b_SurfelsGridHashMap,
        b_SurfelsGridData,
        b_InSurfelsLighting,
        b_SurfelsLastUsage);
    reflected += giContribution * pbr_brdf_diffuse(normalWS, viewWS, normalWS, pbr);

    // Fallback env reflection for metallic secondary hits, gated by a sky visibility ray
    // so occluded indoor metals don't leak the bright outdoor skybox through walls/roofs.
    if (pbr.metalness > 0.0f)
    {
        const float3 secReflectDir = reflect(-viewWS, normalWS);
        if (!trace_shadow_ray(positionWS, normalWS, secReflectDir, c_PushConstants.maxDistance))
        {
            const float3 envColor = sample_skybox(secReflectDir);
            const float NdotV = max(dot(normalWS, viewWS), 1e-5f);
            const float2 dfg = pbr_env_brdf_approx(pbr.roughness, NdotV);
            const float3 F0 = lerp(float3(pbr_f0(pbr.ior)), pbr.albedo, pbr.metalness);
            const float3 specWeight = F0 * dfg.x + dfg.y;
            reflected += envColor * specWeight * pbr.metalness;
        }
    }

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

    const uint2 jitterOffset = uint2(c_PushConstants.frameIndex & 1u, (c_PushConstants.frameIndex >> 1u) & 1u);
    const uint2 screenPos = min(blockOrigin + jitterOffset, resolution - 1u);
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

    visibility_buffer_data vb;
    visibility_buffer_parse_instance_ids(t_InVisibilityBuffer[screenPos].x, vb);
    const gpu_material mat = get_instance_data(vb.instanceTableId, Materials, vb.instanceId);

    const float3 normalWS = normalize(g1.normal);
    const float baseRoughness = clamp(g1.roughness, 0.02f, 1.0f);
    const float coatRoughness = clamp(mat.coatRoughness, 0.02f, 1.0f);
    // Use the dominant coat lobe roughness so clearcoated materials trace sharp reflections
    // even when their underlying base layer is rough.
    const float roughness =
        mat.coatWeight > 0.0f ? lerp(baseRoughness, min(baseRoughness, coatRoughness), mat.coatWeight) : baseRoughness;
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

    uint seed = random_seed(screenPos.y * resolution.x + screenPos.x,
        c_PushConstants.randomSeed ^ (c_PushConstants.frameIndex * 1664525u + 1013904223u));

    const float3 H = random_sample_ggx_vndf_normal(normalWS, viewWS, roughness, random_uniform_2d(seed));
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

        uint instanceTableId;
        uint instanceId;
        instance_parse_global_id(query.CommittedInstanceID(), instanceTableId, instanceId);

        const mesh_handle mesh = get_instance_data(instanceTableId, MeshHandles, instanceId);
        const gpu_material material = get_instance_data(instanceTableId, Materials, instanceId);

        const float2 hitBary = query.CommittedTriangleBarycentrics();
        barycentric_coords bc;
        bc.lambda = float3(1.0f - hitBary.x - hitBary.y, hitBary.x, hitBary.y);

        const mesh_table meshTable = mesh_table_fetch(mesh);
        const uint3 vertexIndices = mesh_get_primitive_indices(meshTable, mesh, query.CommittedPrimitiveIndex());

        float3 triPos[3];
        float3 triNormal[3];
        float2 triUV0[3];

        [unroll]
        for (uint i = 0u; i < 3u; ++i)
        {
            const uint vertexId = vertexIndices[i];
            triPos[i] = mesh_get_position(meshTable, vertexId);
            triNormal[i] = mesh_get_normal(meshTable, vertexId);
            triUV0[i] = mesh_get_uv0(meshTable, vertexId);
        }

        const float3x4 o2w = query.CommittedObjectToWorld3x4();
        const float3x4 w2o = query.CommittedWorldToObject3x4();

        const float3 hitPosMS = barycentric_interpolate(bc, triPos);
        const float3 hitNormalMS = barycentric_interpolate(bc, triNormal);
        const float2 hitUV0 = barycentric_interpolate(bc, triUV0);

        const float3 hitPosWS = mul(o2w, float4(hitPosMS, 1.0f));
        float3 hitNormalWS = normalize(mul(hitNormalMS, (float3x3) w2o));

        if (dot(hitNormalWS, -rayDesc.Direction) < 0.0f)
        {
            hitNormalWS = -hitNormalWS;
        }

        const float3 p0WS = mul(o2w, float4(triPos[0], 1.0f));
        const float3 p1WS = mul(o2w, float4(triPos[1], 1.0f));
        const float3 p2WS = mul(o2w, float4(triPos[2], 1.0f));

        const ray_cone coneAtHit = ray_cone_propagate(bounceCone, hitDist);
        const float lodBase = ray_cone_compute_lod_base(coneAtHit,
            rayDesc.Direction,
            hitNormalWS,
            p0WS,
            p1WS,
            p2WS,
            triUV0[0],
            triUV0[1],
            triUV0[2]);

        const pbr_material pbr = pbr_extract_parameters_lod(material, hitUV0, lodBase);
        radiance = shade_hit(hitPosWS, hitNormalWS, -rayDesc.Direction, pbr, seed);
    }
    else
    {
        hitDist = c_PushConstants.maxDistance;
        radiance = sample_skybox(rayDesc.Direction);
    }

    const float normHitDist = nrd_reblur_get_norm_hit_dist(hitDist, viewZ, hitDistParams, roughness);
    t_OutReflections[outputCoord] = nrd_reblur_pack_radiance_and_norm_hit_dist(radiance, normHitDist, true);
}
