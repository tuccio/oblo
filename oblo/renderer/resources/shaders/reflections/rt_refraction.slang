import deferred.gbuffer;
import reflections.rt_common;
import renderer.camera;
import renderer.instances;
import renderer.lights;
import renderer.material;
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
[[vk::binding(12, 0), vk::image_format("rg32ui")]]
RWTexture2D<uint2> t_InVisibilityBuffer;
[[vk::binding(13, 0), vk::image_format("rgba16f")]]
RWTexture2D<float4> t_InOutShadedImage;
[[vk::binding(14, 0)]]
StructuredBuffer<uint> b_GlassTiles;

[[vk::binding(16, 0)]]
ConstantBuffer<camera_buffer> b_CameraBuffer;

#if USE_SURFEL_GI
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
#endif

float3 shade_refract_hit(float3 hitPosWS, float3 hitNormalWS, float3 viewWS, pbr_material pbr)
{
    float3 color = pbr.emissive;

    // Direct lighting with directional shadow rays so shadowed regions seen through glass stay shadowed.
    color += rt_eval_direct_lighting_directional(u_SceneTLAS,
        b_LightConfig,
        b_LightData,
        hitPosWS,
        hitNormalWS,
        viewWS,
        pbr,
        0.01f,
        true);

#if USE_SURFEL_GI
    // Surfel GI on the refracted hit so interiors match the main deferred pass.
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
    color += rt_metallic_surfel_fallback(hitNormalWS, viewWS, pbr, giContribution);
#else
    const float skyFactor = 0.5f + 0.5f * hitNormalWS.y;
    color += pbr.albedo * rt_sample_skybox(b_SkyboxSettings, hitNormalWS) * (0.25f + 0.25f * skyFactor) *
        (1.0f - pbr.metalness);

    if (pbr.metalness > 0.0f)
    {
        const float3 secRefl = reflect(-viewWS, hitNormalWS);
        if (!rt_trace_shadow_ray(u_SceneTLAS, hitPosWS, hitNormalWS, secRefl, 40.0f, 0.01f))
        {
            const float NdotV = max(dot(hitNormalWS, viewWS), 1e-5f);
            const float2 dfg = pbr_env_brdf_approx(pbr.roughness, NdotV);
            const float3 F0 = lerp(float3(pbr_f0(pbr.ior)), pbr.albedo, pbr.metalness);
            color += rt_sample_skybox(b_SkyboxSettings, secRefl) * (F0 * dfg.x + dfg.y) * pbr.metalness;
        }
    }
#endif

    return color;
}

float3 trace_refract_ray(float3 origin, float3 dir, float ior, out float outDist)
{
    RayDesc rayDesc;
    rayDesc.Origin = origin;
    rayDesc.Direction = dir;
    rayDesc.TMin = 0.01f;
    rayDesc.TMax = 40.0f;

    RayQuery<RAY_FLAG_FORCE_OPAQUE> query;
    query.TraceRayInline(u_SceneTLAS, RAY_FLAG_NONE, 0xff, rayDesc);
    query.Proceed();

    if (query.CommittedStatus() != COMMITTED_TRIANGLE_HIT)
    {
        outDist = 0.8f;
        return rt_sample_skybox(b_SkyboxSettings, rayDesc.Direction);
    }

    outDist = min(query.CommittedRayT(), 2.5f);

    const rt_hit_surface hit = rt_fetch_hit_surface(query.CommittedInstanceID(),
        query.CommittedPrimitiveIndex(),
        query.CommittedTriangleBarycentrics(),
        query.CommittedWorldToObject3x4(),
        rayDesc.Origin,
        rayDesc.Direction,
        query.CommittedRayT());

    // If we hit the back face of a transmissive shell, trace one exit ray to see the scene behind it.
    if (hit.material->transmissionWeight > 0.0f)
    {
        float3 exitDir = refract(rayDesc.Direction, hit.normalWS, ior);
        if (dot(exitDir, exitDir) < 1e-4f)
        {
            exitDir = reflect(rayDesc.Direction, hit.normalWS);
        }
        exitDir = normalize(exitDir);

        RayDesc exitRay;
        exitRay.Origin = hit.positionWS - hit.normalWS * 0.01f;
        exitRay.Direction = exitDir;
        exitRay.TMin = 0.01f;
        exitRay.TMax = 40.0f;

        RayQuery<RAY_FLAG_FORCE_OPAQUE> exitQuery;
        exitQuery.TraceRayInline(u_SceneTLAS, RAY_FLAG_NONE, 0xff, exitRay);
        exitQuery.Proceed();

        if (exitQuery.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
        {
            const rt_hit_surface exitHit = rt_fetch_hit_surface(exitQuery.CommittedInstanceID(),
                exitQuery.CommittedPrimitiveIndex(),
                exitQuery.CommittedTriangleBarycentrics(),
                exitQuery.CommittedWorldToObject3x4(),
                exitRay.Origin,
                exitRay.Direction,
                exitQuery.CommittedRayT());

            const pbr_material ePbr = pbr_extract_parameters_lod(exitHit.material, exitHit.uv0, 0.0f);
            return shade_refract_hit(exitHit.positionWS, exitHit.normalWS, -exitRay.Direction, ePbr);
        }

        return rt_sample_skybox(b_SkyboxSettings, exitRay.Direction);
    }

    const pbr_material hitPbr = pbr_extract_parameters_lod(hit.material, hit.uv0, 0.0f);
    return shade_refract_hit(hit.positionWS, hit.normalWS, -rayDesc.Direction, hitPbr);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 groupId: SV_GroupID, uint groupIndex: SV_GroupIndex)
{
    const uint packedTile = b_GlassTiles[groupId.x];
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
    const float transmissionWeight = mat->transmissionWeight;
    if (transmissionWeight <= 0.0f)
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
    float3 normalWS = normalize(g1.normal);
    const float3 viewWS = normalize(b_CameraBuffer.position - positionWS);
    const float NdotV = max(dot(normalWS, viewWS), 1e-5f);

    // Microfacet jitter for frosted / rough glass.
    if (g1.roughness > 0.04f)
    {
        uint seed = random_seed(screenPos.y * resolution.x + screenPos.x, 0x9e3779b9u);
        normalWS =
            random_sample_ggx_vndf_normal(normalWS, viewWS, clamp(g1.roughness, 0.04f, 1.0f), random_uniform_2d(seed));
    }

    const float ior = max(mat->ior, 1.0f);
    const float F0 = pbr_f0(ior);
    const float F = pbr_fresnel_schlick(NdotV, F0);
    const float3 rayDir = -viewWS;

    // Center (green) ray determines optical thickness; subtle RGB dispersion on R/B for clear glass.
    float3 refractDirG = refract(rayDir, normalWS, 1.0f / ior);
    const bool tir = dot(refractDirG, refractDirG) < 1e-4f;
    if (tir)
    {
        refractDirG = reflect(rayDir, normalWS);
    }
    refractDirG = normalize(refractDirG);
    const float3 origin = positionWS + (tir ? normalWS : -normalWS) * 0.01f;

    float opticalDist = 0.8f;
    float3 transmitted;

#if USE_DISPERSION
    if (!tir && g1.roughness < 0.15f)
    {
        const float dispersion = 0.025f;
        float3 dirR = refract(rayDir, normalWS, 1.0f / max(ior - dispersion, 1.0f));
        float3 dirB = refract(rayDir, normalWS, 1.0f / (ior + dispersion));
        dirR = dot(dirR, dirR) > 1e-4f ? normalize(dirR) : refractDirG;
        dirB = dot(dirB, dirB) > 1e-4f ? normalize(dirB) : refractDirG;

        float dummyDist = 0.0f;
        const float r = trace_refract_ray(origin, dirR, max(ior - dispersion, 1.0f), dummyDist).r;
        const float g = trace_refract_ray(origin, refractDirG, ior, opticalDist).g;
        const float b = trace_refract_ray(origin, dirB, ior + dispersion, dummyDist).b;
        transmitted = float3(r, g, b);
    }
    else
    {
        transmitted = trace_refract_ray(origin, refractDirG, ior, opticalDist);
    }
#else
    transmitted = trace_refract_ray(origin, refractDirG, ior, opticalDist);
#endif

    // Beer-Lambert absorption through colored glass (thick paths look richer/darker).
    const float3 absorption = max(float3(1.0f) - mat->albedo, float3(0.0f));
    const float3 transmittance = exp(-absorption * opticalDist * 2.5f);
    const float3 glassColor = transmitted * transmittance * (1.0f - F) * saturate(transmissionWeight);

    const float4 baseShaded = t_InOutShadedImage[screenPos];
    t_InOutShadedImage[screenPos] = float4(baseShaded.rgb + glassColor, baseShaded.a);
}
