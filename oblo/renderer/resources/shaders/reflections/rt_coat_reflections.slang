import deferred.gbuffer;
import renderer.camera;
import renderer.geometry.barycentric;
import renderer.instance_id;
import renderer.instances;
import renderer.lights;
import renderer.material;
import renderer.meshes.mesh_attributes;
import renderer.meshes.mesh_handle;
import renderer.meshes.mesh_indices_rt;
import renderer.meshes.mesh_table;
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

[[vk::binding(5, 0)]]
Texture2D<float4> t_InAmbientOcclusion;

[[vk::binding(8, 0)]]
RaytracingAccelerationStructure u_SceneTLAS;

[[vk::binding(10, 0)]]
Texture2D<float> t_InDepthBuffer;
[[vk::binding(11, 0), vk::image_format("rgb10_a2")]]
RWTexture2D<float4> t_InGBuffer1;
[[vk::binding(12, 0), vk::image_format("rg32ui")]]
RWTexture2D<uint2> t_InVisibilityBuffer;
[[vk::binding(13, 0), vk::image_format("rgba16f")]]
RWTexture2D<float4> t_InOutShadedImage;
[[vk::binding(14, 0)]]
StructuredBuffer<uint> b_CoatTiles;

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

float3 sample_skybox(float3 dir)
{
    const float2 uv = skybox_uv_from_ray_direction(dir);
    return texture_sample_2d_lod(b_SkyboxSettings.g_SkyboxTexture, sampler_id.linear_repeat, uv, 0.0f).xyz *
        b_SkyboxSettings.g_SkyboxMultiplier;
}

bool trace_shadow_ray(float3 origin, float3 normalWS, float3 L, float tMax)
{
    const float bias = 0.01f;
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

float3 shade_coat_hit(float3 hitPosWS, float3 hitNormalWS, float3 viewWS, pbr_material pbr)
{
    float3 color = pbr.emissive;

    for (uint lightIndex = 0u; lightIndex < b_LightConfig.lightsCount; ++lightIndex)
    {
        const light_data light = b_LightData[lightIndex];
        float3 L;
        const float3 contribution = light_contribution(light, hitPosWS, L);
        if (dot(hitNormalWS, L) <= 0.0f || max(max(contribution.x, contribution.y), contribution.z) <= 0.0f)
        {
            continue;
        }

        if (light.type == uint(light_type.directional) && trace_shadow_ray(hitPosWS, hitNormalWS, L, 1e6f))
        {
            continue;
        }

        color += contribution * pbr_brdf_diffuse(hitNormalWS, viewWS, L, pbr);
    }

    const float3 giContribution = surfel_calculate_contribution(hitPosWS,
        hitNormalWS,
        SURFEL_SECONDARY_USAGE_PRIORITY_PENALTY,
        b_SurfelsData,
        b_SurfelsGrid,
        b_SurfelsGridHeader,
        b_SurfelsGridHashMap,
        b_SurfelsGridData,
        b_InSurfelsLighting,
        b_SurfelsLastUsage,
        false);

    color += giContribution * pbr_brdf_diffuse(hitNormalWS, viewWS, hitNormalWS, pbr);

    if (pbr.metalness > 0.0f)
    {
        const float3 secRefl = reflect(-viewWS, hitNormalWS);
        if (!trace_shadow_ray(hitPosWS, hitNormalWS, secRefl, 40.0f))
        {
            const float NdotV = max(dot(hitNormalWS, viewWS), 1e-5f);
            const float2 dfg = pbr_env_brdf_approx(pbr.roughness, NdotV);
            const float3 F0 = lerp(float3(pbr_f0(pbr.ior)), pbr.albedo, pbr.metalness);
            color += sample_skybox(secRefl) * (F0 * dfg.x + dfg.y) * pbr.metalness;
        }
    }

    return color;
}

// Sharp full-resolution clearcoat reflection pass.
// Dispatched indirectly over only 8x8 tiles containing coatWeight > 0 pixels and added in-place,
// allowing the base metallic/dielectric lobe to keep its true rougher reflection from rt_reflections + NRD.
[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 groupId: SV_GroupID, uint groupIndex: SV_GroupIndex)
{
    const uint packedTile = b_CoatTiles[groupId.x];
    const uint2 tileCoord = uint2(packedTile & 0xffffu, packedTile >> 16u);
    const uint2 screenPos = tileCoord * 8u + quad_remap_lane_8x8(groupIndex);

    uint2 resolution;
    t_InOutShadedImage.GetDimensions(resolution.x, resolution.y);

    if (screenPos.x >= resolution.x || screenPos.y >= resolution.y)
    {
        return;
    }

    const uint2 visData = t_InVisibilityBuffer[screenPos];
    visibility_buffer_data vb;
    if (!visibility_buffer_parse(visData, vb))
    {
        return;
    }

    gpu_material* mat = get_instance_data_ptr(vb.instanceTableId, Materials, vb.instanceId);
    const float coatWeight = mat->coatWeight;
    if (coatWeight <= 0.0f)
    {
        return;
    }

    float3 positionWS;
    if (!camera_reconstruct_world_position(b_CameraBuffer, t_InDepthBuffer, screenPos, resolution, positionWS))
    {
        return;
    }

    gbuffer1 g1;
    gbuffer_unpack(g1, t_InGBuffer1[screenPos]);
    const float3 normalWS = normalize(g1.normal);
    const float3 viewWS = normalize(b_CameraBuffer.position - positionWS);
    const float NdotV = max(dot(normalWS, viewWS), 1e-5f);
    const float coatRoughness = clamp(mat->coatRoughness, 0.02f, 1.0f);

    float3 H = normalWS;
    if (coatRoughness > 0.04f)
    {
        uint seed = random_seed(screenPos.y * resolution.x + screenPos.x, 0x517cc1b7u);
        H = random_sample_ggx_vndf_normal(normalWS, viewWS, coatRoughness, random_uniform_2d(seed));
    }

    float3 reflectDir = reflect(-viewWS, H);
    if (dot(reflectDir, normalWS) <= 0.0f)
    {
        reflectDir = reflect(-viewWS, normalWS);
    }

    RayDesc rayDesc;
    rayDesc.Origin = positionWS + normalWS * 0.01f;
    rayDesc.Direction = normalize(reflectDir);
    rayDesc.TMin = 0.01f;
    rayDesc.TMax = 40.0f;

    RayQuery<RAY_FLAG_FORCE_OPAQUE> query;
    query.TraceRayInline(u_SceneTLAS, RAY_FLAG_NONE, 0xff, rayDesc);
    query.Proceed();

    float3 coatRadiance;
    if (query.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
    {
        uint instanceTableId;
        uint instanceId;
        instance_parse_global_id(query.CommittedInstanceID(), instanceTableId, instanceId);

        const mesh_handle hitMesh = get_instance_data(instanceTableId, MeshHandles, instanceId);
        gpu_material* hitMat = get_instance_data_ptr(instanceTableId, Materials, instanceId);

        const float2 hitBary = query.CommittedTriangleBarycentrics();
        barycentric_coords bc;
        bc.lambda = float3(1.0f - hitBary.x - hitBary.y, hitBary.x, hitBary.y);

        const mesh_table meshTable = mesh_table_fetch(hitMesh);
        const uint3 vertexIndices = mesh_get_primitive_indices(meshTable, hitMesh, query.CommittedPrimitiveIndex());

        float3 triNormal[3];
        float2 triUV0[3];
        [unroll]
        for (uint i = 0u; i < 3u; ++i)
        {
            const uint vid = vertexIndices[i];
            triNormal[i] = mesh_get_normal(meshTable, vid);
            triUV0[i] = mesh_get_uv0(meshTable, vid);
        }

        const float3x4 w2o = query.CommittedWorldToObject3x4();
        float3 hitNormalWS = normalize(mul(barycentric_interpolate(bc, triNormal), (float3x3) w2o));
        if (dot(hitNormalWS, -rayDesc.Direction) < 0.0f)
        {
            hitNormalWS = -hitNormalWS;
        }
        const float2 hitUV0 = barycentric_interpolate(bc, triUV0);
        const float3 hitPosWS = rayDesc.Origin + rayDesc.Direction * query.CommittedRayT();
        const pbr_material hitPbr = pbr_extract_parameters_lod(hitMat, hitUV0, 0.0f);
        coatRadiance = shade_coat_hit(hitPosWS, hitNormalWS, -rayDesc.Direction, hitPbr);
    }
    else
    {
        coatRadiance = sample_skybox(rayDesc.Direction);
    }

    const float2 screenUV = (float2(screenPos) + 0.5f) / float2(resolution);
    const float ao = t_InAmbientOcclusion.SampleLevel(g_Samplers[uint(sampler_id.linear_repeat)], screenUV, 0.0f).r;
    const float2 coatDfg = pbr_env_brdf_approx(coatRoughness, NdotV);
    const float3 coatSpecWeight = pbr_env_brdf_multiscatter(float3(pbr_f0(mat->coatIOR)), coatDfg) * coatWeight;
    const float coatSpecAO = pbr_specular_occlusion(NdotV, ao, coatRoughness);

    const float4 baseShaded = t_InOutShadedImage[screenPos];
    t_InOutShadedImage[screenPos] = float4(baseShaded.rgb + coatSpecAO * coatRadiance * coatSpecWeight, baseShaded.a);
}
