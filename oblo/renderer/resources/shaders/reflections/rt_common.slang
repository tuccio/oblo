module rt_common;

import renderer.geometry.barycentric;
import renderer.instance_id;
import renderer.instances;
import renderer.lights;
import renderer.material;
import renderer.meshes.mesh_attributes;
import renderer.meshes.mesh_handle;
import renderer.meshes.mesh_indices_rt;
import renderer.meshes.mesh_table;
import renderer.random.random;
import renderer.shading.pbr;
import renderer.textures;
import skybox.skybox_utility;

public struct skybox_settings
{
    public float3 g_SkyboxMultiplier;
    public uint g_SkyboxTexture;
};

public float3 rt_sample_skybox(skybox_settings settings, float3 dir)
{
    const float2 uv = skybox_uv_from_ray_direction(dir);
    return texture_sample_2d_lod(settings.g_SkyboxTexture, sampler_id.linear_repeat, uv, 0.0f).xyz *
        settings.g_SkyboxMultiplier;
}

public bool rt_trace_shadow_ray(
    RaytracingAccelerationStructure tlas, float3 origin, float3 normalWS, float3 L, float tMax, float bias)
{
    RayDesc shadowRay;
    shadowRay.Origin = origin + normalWS * bias;
    shadowRay.Direction = L;
    shadowRay.TMin = bias;
    shadowRay.TMax = tMax;

    RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_SKIP_CLOSEST_HIT_SHADER>
        shadowQuery;
    shadowQuery.TraceRayInline(tlas, RAY_FLAG_NONE, 0xff, shadowRay);
    shadowQuery.Proceed();

    return shadowQuery.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
}

public struct rt_hit_surface
{
    public float3 positionWS;
    public float3 normalWS;
    public float2 uv0;
    public gpu_material* material;
};

public struct rt_hit_triangle
{
    public rt_hit_surface surface;
    public float3 p0WS;
    public float3 p1WS;
    public float3 p2WS;
    public float2 uv0;
    public float2 uv1;
    public float2 uv2;
};

// Lightweight hit fetch for shaders that don't need world-space triangle positions (coat, refraction).
public rt_hit_surface rt_fetch_hit_surface(uint committedInstanceId,
    uint committedPrimitiveIndex,
    float2 committedBary,
    float3x4 w2o,
    float3 rayOrigin,
    float3 rayDir,
    float rayT)
{
    uint instanceTableId;
    uint instanceId;
    instance_parse_global_id(committedInstanceId, instanceTableId, instanceId);

    const mesh_handle hitMesh = get_instance_data(instanceTableId, MeshHandles, instanceId);
    gpu_material* hitMat = get_instance_data_ptr(instanceTableId, Materials, instanceId);

    barycentric_coords bc;
    bc.lambda = float3(1.0f - committedBary.x - committedBary.y, committedBary.x, committedBary.y);

    const mesh_table meshTable = mesh_table_fetch(hitMesh);
    const uint3 vertexIndices = mesh_get_primitive_indices(meshTable, hitMesh, committedPrimitiveIndex);

    float3 triNormal[3];
    float2 triUV0[3];
    [unroll]
    for (uint i = 0u; i < 3u; ++i)
    {
        const uint vid = vertexIndices[i];
        triNormal[i] = mesh_get_normal(meshTable, vid);
        triUV0[i] = mesh_get_uv0(meshTable, vid);
    }

    float3 hitNormalWS = normalize(mul(barycentric_interpolate(bc, triNormal), (float3x3) w2o));
    if (dot(hitNormalWS, -rayDir) < 0.0f)
    {
        hitNormalWS = -hitNormalWS;
    }

    rt_hit_surface hit;
    hit.positionWS = rayOrigin + rayDir * rayT;
    hit.normalWS = hitNormalWS;
    hit.uv0 = barycentric_interpolate(bc, triUV0);
    hit.material = hitMat;
    return hit;
}

// Full triangle hit fetch including world-space vertex positions and UVs for ray-cone texture LOD.
public rt_hit_triangle rt_fetch_hit_triangle(uint committedInstanceId,
    uint committedPrimitiveIndex,
    float2 committedBary,
    float3x4 o2w,
    float3x4 w2o,
    float3 rayDir)
{
    uint instanceTableId;
    uint instanceId;
    instance_parse_global_id(committedInstanceId, instanceTableId, instanceId);

    const mesh_handle hitMesh = get_instance_data(instanceTableId, MeshHandles, instanceId);
    gpu_material* hitMat = get_instance_data_ptr(instanceTableId, Materials, instanceId);

    barycentric_coords bc;
    bc.lambda = float3(1.0f - committedBary.x - committedBary.y, committedBary.x, committedBary.y);

    const mesh_table meshTable = mesh_table_fetch(hitMesh);
    const uint3 vertexIndices = mesh_get_primitive_indices(meshTable, hitMesh, committedPrimitiveIndex);

    float3 triPos[3];
    float3 triNormal[3];
    float2 triUV0[3];
    [unroll]
    for (uint i = 0u; i < 3u; ++i)
    {
        const uint vid = vertexIndices[i];
        triPos[i] = mesh_get_position(meshTable, vid);
        triNormal[i] = mesh_get_normal(meshTable, vid);
        triUV0[i] = mesh_get_uv0(meshTable, vid);
    }

    const float3 hitPosMS = barycentric_interpolate(bc, triPos);
    const float3 hitNormalMS = barycentric_interpolate(bc, triNormal);

    float3 hitNormalWS = normalize(mul(hitNormalMS, (float3x3) w2o));
    if (dot(hitNormalWS, -rayDir) < 0.0f)
    {
        hitNormalWS = -hitNormalWS;
    }

    rt_hit_triangle tri;
    tri.surface.positionWS = mul(o2w, float4(hitPosMS, 1.0f));
    tri.surface.normalWS = hitNormalWS;
    tri.surface.uv0 = barycentric_interpolate(bc, triUV0);
    tri.surface.material = hitMat;
    tri.p0WS = mul(o2w, float4(triPos[0], 1.0f));
    tri.p1WS = mul(o2w, float4(triPos[1], 1.0f));
    tri.p2WS = mul(o2w, float4(triPos[2], 1.0f));
    tri.uv0 = triUV0[0];
    tri.uv1 = triUV0[1];
    tri.uv2 = triUV0[2];
    return tri;
}

// 1-sample RIS (Talbot et al. 2005) across all lights (directional + punctual)
// so direct lighting at secondary hits costs at most 1 shadow ray per hit.
public float3 rt_eval_direct_lighting_ris(RaytracingAccelerationStructure tlas,
    light_config lightConfig,
    StructuredBuffer<light_data> lightData,
    float3 positionWS,
    float3 normalWS,
    float3 viewWS,
    pbr_material pbr,
    float bias,
    inout uint seed)
{
    float risWeightSum = 0.0f;
    float risChosenWeight = 0.0f;
    float3 risChosenRadiance = float3(0.0f);
    float3 risChosenL = float3(0.0f);
    float risChosenMaxDist = 0.0f;

    for (uint lightIndex = 0u; lightIndex < lightConfig.lightsCount; ++lightIndex)
    {
        const light_data light = lightData[lightIndex];
        float3 L;
        const float3 contribution = light_contribution(light, positionWS, L);

        if (dot(normalWS, L) <= 0.0f || max(max(contribution.x, contribution.y), contribution.z) <= 0.0f)
        {
            continue;
        }

        const float3 unshadowed = contribution * pbr_brdf_diffuse(normalWS, viewWS, L, pbr);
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
            risChosenMaxDist = light.type == uint(light_type.directional) ? 1e6f : length(light.position - positionWS);
        }
    }

    if (risChosenWeight > 0.0f && !rt_trace_shadow_ray(tlas, positionWS, normalWS, risChosenL, risChosenMaxDist, bias))
    {
        return risChosenRadiance * (risWeightSum / risChosenWeight);
    }

    return float3(0.0f);
}

// Deterministic direct lighting with shadow rays for directional lights (used by sharp coat/refraction).
public float3 rt_eval_direct_lighting_directional(RaytracingAccelerationStructure tlas,
    light_config lightConfig,
    StructuredBuffer<light_data> lightData,
    float3 positionWS,
    float3 normalWS,
    float3 viewWS,
    pbr_material pbr,
    float bias,
    bool useFullBrdf)
{
    float3 color = float3(0.0f);

    for (uint lightIndex = 0u; lightIndex < lightConfig.lightsCount; ++lightIndex)
    {
        const light_data light = lightData[lightIndex];
        float3 L;
        const float3 contribution = light_contribution(light, positionWS, L);

        if (dot(normalWS, L) <= 0.0f || max(max(contribution.x, contribution.y), contribution.z) <= 0.0f)
        {
            continue;
        }

        if (light.type == uint(light_type.directional) &&
            rt_trace_shadow_ray(tlas, positionWS, normalWS, L, 1e6f, bias))
        {
            continue;
        }

        color += contribution *
            (useFullBrdf ? pbr_brdf(normalWS, viewWS, L, pbr) : pbr_brdf_diffuse(normalWS, viewWS, L, pbr));
    }

    return color;
}

// Approximate metallic secondary reflections using surfel GI instead of tracing an extra
// sky-visibility ray (avoids both the incoherent bounce ray and indoor skybox leaks).
public float3 rt_metallic_surfel_fallback(float3 normalWS, float3 viewWS, pbr_material pbr, float3 giContribution)
{
    if (pbr.metalness <= 0.0f)
    {
        return float3(0.0f);
    }

    const float NdotV = max(dot(normalWS, viewWS), 1e-5f);
    const float2 dfg = pbr_env_brdf_approx(pbr.roughness, NdotV);
    const float3 F0 = lerp(float3(pbr_f0(pbr.ior)), pbr.albedo, pbr.metalness);
    const float3 specWeight = F0 * dfg.x + dfg.y;
    return giContribution * specWeight * pbr.metalness;
}
