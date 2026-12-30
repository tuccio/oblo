import pathtracing.pathtracing;
import renderer.constants;
import renderer.geometry.barycentric;
import renderer.geometry.ray_cone;
import renderer.instance_id;
import renderer.instances;
import renderer.lights;
import renderer.material;
import renderer.meshes.mesh_attributes;
import renderer.meshes.mesh_handle;
import renderer.meshes.mesh_indices_rt;
import renderer.meshes.mesh_table;
import renderer.random.random;
import renderer.random.sampling;
import renderer.shading.pbr;
import renderer.shading.pbr_utility;

[[vk::binding(0, 0)]]
ConstantBuffer<light_config> b_LightConfig;
[[vk::binding(1, 0)]]
StructuredBuffer<light_data> b_LightData;
[[vk::binding(11, 0)]]
RaytracingAccelerationStructure u_SceneTLAS;

bool raytrace_visibility(float3 positionWS, float3 L, float tMax)
{
    RayDesc ray;
    ray.Origin = positionWS;
    ray.Direction = L;
    ray.TMin = 1e-3f;
    ray.TMax = tMax;

    shadow_payload shadow;
    shadow.isShadowed = true;

    TraceRay(u_SceneTLAS,
        RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_SKIP_CLOSEST_HIT_SHADER,
        0xff,
        0,
        0,
        1,
        ray,
        shadow);
    return !shadow.isShadowed;
}

[shader("closesthit")]
void main(inout pathtracing_payload payload, in BuiltInTriangleIntersectionAttributes attribs)
{
    uint instanceTableId;
    uint instanceId;
    instance_parse_global_id(InstanceID(), instanceTableId, instanceId);

    const mesh_handle mesh = get_instance_data(instanceTableId, MeshHandles, instanceId);
    const gpu_material material = get_instance_data(instanceTableId, Materials, instanceId);

    barycentric_coords bc;
    bc.lambda =
        float3(1.0f - attribs.barycentrics.x - attribs.barycentrics.y, attribs.barycentrics.x, attribs.barycentrics.y);

    float2 triangleUV0[3];
    float3 trianglePosition[3];
    float3 triangleNormal[3];

    const mesh_table meshTable = mesh_table_fetch(mesh);
    const uint3 vertexIndices = mesh_get_primitive_indices(meshTable, mesh, PrimitiveIndex());

    [unroll]
    for (uint i = 0u; i < 3u; ++i)
    {
        const uint vertexId = vertexIndices[i];
        trianglePosition[i] = mesh_get_position(meshTable, vertexId);
        triangleNormal[i] = mesh_get_normal(meshTable, vertexId);
        triangleUV0[i] = mesh_get_uv0(meshTable, vertexId);
    }

    const float3 position = barycentric_interpolate(bc, trianglePosition);
    const float3 normal = barycentric_interpolate(bc, triangleNormal);
    const float2 uv0 = barycentric_interpolate(bc, triangleUV0);

    const float3x4 o2w = ObjectToWorld3x4();
    const float3x4 w2o = WorldToObject3x4();
    const float3 positionWS = mul(o2w, float4(position, 1.0f));
    const float3 normalWS = normalize(mul(normal, (float3x3) w2o));

    ray_cone cone;
    cone.width = payload.coneWidth;
    cone.spreadAngle = payload.coneSpreadAngle;
    const ray_cone coneAtHit = ray_cone_propagate(cone, RayTCurrent());

    const bool hasAnyTexture =
        material.albedoTexture != 0u || material.metalnessRoughnessTexture != 0u || material.emissiveTexture != 0u;
    float lodBase = 0.0f;
    if (hasAnyTexture)
    {
        const float3 p0WS = mul(o2w, float4(trianglePosition[0], 1.0f));
        const float3 p1WS = mul(o2w, float4(trianglePosition[1], 1.0f));
        const float3 p2WS = mul(o2w, float4(trianglePosition[2], 1.0f));

        lodBase = ray_cone_compute_lod_base(coneAtHit,
            WorldRayDirection(),
            normalWS,
            p0WS,
            p1WS,
            p2WS,
            triangleUV0[0],
            triangleUV0[1],
            triangleUV0[2]);
    }

    const pbr_material pbr = pbr_extract_parameters_lod(material, uv0, lodBase);

    const float3 rayDir = WorldRayDirection();
    const bool frontFace = dot(normalWS, -rayDir) >= 0.0f;
    const float3 N = frontFace ? normalWS : -normalWS;
    const float3 V = -rayDir;
    const float NdotV = max(dot(N, V), 1e-5f);

    if (payload.depth == 0u)
    {
        // Keep primaryAlbedo = 1 so NRD composite preserves true color for metals, glass, thin-film, coat, and fuzz.
        payload.primaryAlbedo = float3(1.0f);
        payload.primaryEmissive = pbr.emissive;
        payload.primaryPositionWS = positionWS;
        payload.primaryNormalWS = N;
        payload.primaryRoughness = pbr.roughness;
        payload.primaryHit = true;
    }
    else if (payload.depth == 1u)
    {
        if (payload.primaryIsSpecular)
        {
            payload.specHitDistance = RayTCurrent();
        }
        else
        {
            payload.diffHitDistance = RayTCurrent();
        }
    }

    // Apply Beer-Lambert absorption and fast exit path when inside a transmissive dielectric medium.
    if (!frontFace && pbr.transmissionWeight > 0.0f)
    {
        const float3 absorption = max(float3(1.0f) - pbr.albedo, float3(0.0f));
        payload.throughput *= exp(-absorption * RayTCurrent() * 2.5f);

        const float3 H = pbr.roughness > 0.02f
            ? random_sample_ggx_vndf_normal(N, V, clamp(pbr.roughness, 0.02f, 1.0f), random_uniform_2d(payload.seed))
            : N;
        const float eta = max(pbr.ior, 1.0f);
        const float3 refrDir = refract(rayDir, H, eta);
        const bool tir = dot(refrDir, refrDir) < 1e-4f;
        const float cosTheta = max(dot(V, H), 1e-5f);
        const float fresnel = pbr_fresnel_schlick(cosTheta, pbr_f0(eta));

        if (tir || random_uniform_1d(payload.seed) < fresnel)
        {
            payload.direction = normalize(reflect(rayDir, H));
            payload.origin = positionWS + N * 1e-4f;
        }
        else
        {
            payload.direction = normalize(refrDir);
            payload.origin = positionWS - N * 1e-4f;
        }

        const float specSpread = max(pbr.roughness * pbr.roughness * 0.5f, 0.01f);
        const ray_cone nextCone = ray_cone_bounce(coneAtHit, 0.0f, specSpread);
        payload.coneWidth = nextCone.width;
        payload.coneSpreadAngle = nextCone.spreadAngle;
        return;
    }

    if (b_LightConfig.lightsCount > 0u && pbr.transmissionWeight < 0.99f)
    {
        const uint lightIndex = hash_pcg(payload.seed) % b_LightConfig.lightsCount;
        const light_data light = b_LightData[lightIndex];

        float maxDistance = 1e6f;
        float3 lightIntensity = float3(0.0f);
        float3 L = float3(0.0f, 1.0f, 0.0f);

        if (light.type == uint(light_type.directional))
        {
            L = -light.direction;
            lightIntensity = light.intensity;
        }
        else
        {
            const float3 diskOffset = random_sample_uniform_disk(light.shadowPunctualRadius,
                light.direction,
                random_uniform_2d(payload.seed));
            const float3 weightedDir = (light.position + diskOffset) - positionWS;
            const float attenuation = light_distance_attenuation(weightedDir, light.invSqrRadius);
            L = normalize(weightedDir);
            maxDistance = length(weightedDir);
            lightIntensity = attenuation * light.intensity;
        }

        const bool hasIntensity = max(max(lightIntensity.x, lightIntensity.y), lightIntensity.z) > 0.0f;
        if (hasIntensity)
        {
            const float NdotL = dot(N, L);
            if (NdotL > 0.0f)
            {
                const bool isVisible = (light.flags & uint(light_flags.shadow_caster)) == 0u ||
                    raytrace_visibility(positionWS + N * 1e-3f, L, maxDistance);

                if (isVisible)
                {
                    float3 diffuseOut;
                    float3 specularOut;
                    pbr_brdf_split(N, V, L, pbr, diffuseOut, specularOut);

                    if (pbr.subsurfaceWeight > 0.0f)
                    {
                        const float3 sssTint = lerp(float3(1.0f), pbr.subsurfaceColor, saturate(pbr.subsurfaceWeight));
                        diffuseOut *= sssTint;
                    }

                    // Punctual and directional lights are not hit by miss rays, so NEE weight is 1.0 (no MIS needed).
                    const float3 lightWeight = payload.throughput * lightIntensity * float(b_LightConfig.lightsCount);
                    if (payload.depth == 0u)
                    {
                        payload.diffRadiance += diffuseOut * lightWeight;
                        payload.specRadiance += specularOut * lightWeight;
                    }
                    else if (payload.primaryIsSpecular)
                    {
                        payload.specRadiance += (diffuseOut + specularOut) * lightWeight;
                    }
                    else
                    {
                        payload.diffRadiance += (diffuseOut + specularOut) * lightWeight;
                    }
                }
            }

            if (pbr.subsurfaceWeight > 0.0f && pbr.subsurfaceThickness > 0.0f)
            {
                // Back-lit SSS transmission approximation matching deferred_lighting.slang.
                const float3 backH = normalize(L + N * 0.35f);
                const float backDot = pow(saturate(dot(V, -backH)), 4.0f);
                const float3 backTrans = lightIntensity * backDot * pbr.subsurfaceColor *
                    (pbr.subsurfaceWeight * pbr.subsurfaceThickness * 0.6f) * float(b_LightConfig.lightsCount);
                if (payload.depth == 0u || !payload.primaryIsSpecular)
                {
                    payload.diffRadiance += payload.throughput * backTrans;
                }
                else
                {
                    payload.specRadiance += payload.throughput * backTrans;
                }
            }
        }
    }

    if (payload.depth > 0u)
    {
        const float3 emissiveContrib = min(float3(10.0f), payload.throughput * pbr.emissive);
        if (payload.primaryIsSpecular)
        {
            payload.specRadiance += emissiveContrib;
        }
        else
        {
            payload.diffRadiance += emissiveContrib;
        }
    }

    const float coatF = (frontFace && pbr.coatWeight > 0.0f)
        ? pbr_fresnel_schlick(NdotV, pbr_f0(pbr.coatIOR)) * saturate(pbr.coatWeight)
        : 0.0f;
    const float3 coatTint = (frontFace && pbr.coatWeight > 0.0f)
        ? lerp(float3(1.0f), pbr.coatColor, saturate(pbr.coatWeight))
        : float3(1.0f);

    const float3 baseF0 = lerp(float3(pbr_f0(pbr.ior)), pbr.albedo, pbr.metalness);
    const float3 baseFresnel = pbr_fresnel_schlick(NdotV, baseF0);
    const float3 baseF = pbr.thinFilmWeight > 0.0f
        ? pbr_fresnel_thin_film(NdotV, baseFresnel, pbr.thinFilmIOR, pbr.thinFilmThickness, pbr.thinFilmWeight)
        : baseFresnel;
    const float baseSpecWeight = clamp(max(max(baseF.x, baseF.y), baseF.z), 0.0f, 1.0f);
    const float transProb = saturate(pbr.transmissionWeight) * (1.0f - pbr.metalness);

    const float wCoat = coatF;
    const float wSpec = (1.0f - coatF) * baseSpecWeight;
    const float wTrans = (1.0f - coatF) * (1.0f - baseSpecWeight) * transProb;
    const float wDiff = (1.0f - coatF) * (1.0f - baseSpecWeight) * (1.0f - transProb);
    const float wTotal = max(wCoat + wSpec + wTrans + wDiff, 1e-5f);
    const float pick = random_uniform_1d(payload.seed) * wTotal;

    if (pick < wCoat)
    {
        if (payload.depth == 0u)
        {
            payload.primaryIsSpecular = true;
        }

        const float bounceRoughness = clamp(pbr.coatRoughness, 0.02f, 1.0f);
        const float3 H = random_sample_ggx_vndf_normal(N, V, bounceRoughness, random_uniform_2d(payload.seed));
        float3 reflDir = reflect(-V, H);
        if (dot(reflDir, N) <= 0.0f)
        {
            reflDir = reflect(-V, N);
        }

        payload.direction = normalize(reflDir);
        payload.origin = positionWS + N * 1e-3f;
        const float bounceSpread = bounceRoughness * bounceRoughness * 0.5f;
        const ray_cone nextCone = ray_cone_bounce(coneAtHit, 0.0f, bounceSpread);
        payload.coneWidth = nextCone.width;
        payload.coneSpreadAngle = nextCone.spreadAngle;
    }
    else if (pick < wCoat + wSpec)
    {
        if (payload.depth == 0u)
        {
            payload.primaryIsSpecular = true;
        }

        const float bounceRoughness = clamp(pbr.roughness, 0.02f, 1.0f);
        const float3 H = random_sample_ggx_vndf_normal(N, V, bounceRoughness, random_uniform_2d(payload.seed));
        float3 reflDir = reflect(-V, H);
        if (dot(reflDir, N) <= 0.0f)
        {
            reflDir = reflect(-V, N);
        }

        const float VdotH = max(dot(V, H), 1e-5f);
        const float3 specF0 = pbr_fresnel_schlick(VdotH, baseF0);
        const float3 specF = pbr.thinFilmWeight > 0.0f
            ? pbr_fresnel_thin_film(VdotH, specF0, pbr.thinFilmIOR, pbr.thinFilmThickness, pbr.thinFilmWeight)
            : specF0;

        payload.throughput *= coatTint * (specF / max(baseSpecWeight, 1e-4f));
        payload.direction = normalize(reflDir);
        payload.origin = positionWS + N * 1e-3f;
        const float bounceSpread = bounceRoughness * bounceRoughness * 0.5f;
        const ray_cone nextCone = ray_cone_bounce(coneAtHit, 0.0f, bounceSpread);
        payload.coneWidth = nextCone.width;
        payload.coneSpreadAngle = nextCone.spreadAngle;
    }
    else if (pick < wCoat + wSpec + wTrans)
    {
        if (payload.depth == 0u)
        {
            payload.primaryIsSpecular = true;
        }

        const float3 H = pbr.roughness > 0.02f
            ? random_sample_ggx_vndf_normal(N, V, clamp(pbr.roughness, 0.02f, 1.0f), random_uniform_2d(payload.seed))
            : N;
        const float eta = frontFace ? (1.0f / max(pbr.ior, 1.0f)) : max(pbr.ior, 1.0f);
        const float3 refrDir = refract(rayDir, H, eta);
        const bool tir = dot(refrDir, refrDir) < 1e-4f;

        payload.throughput *= coatTint;
        if (tir)
        {
            payload.direction = normalize(reflect(rayDir, H));
            payload.origin = positionWS + N * 1e-4f;
        }
        else
        {
            if (frontFace)
            {
                // Apply base transmission color on entry so thin/small glass shells keep their tint
                // without needing a separate attenuation distance parameter on gpu_material.
                payload.throughput *= lerp(float3(1.0f), pbr.albedo, saturate(pbr.transmissionWeight));
            }
            payload.direction = normalize(refrDir);
            payload.origin = positionWS - N * 1e-4f;
        }

        const float specSpread = max(pbr.roughness * pbr.roughness * 0.5f, 0.01f);
        const ray_cone nextCone = ray_cone_bounce(coneAtHit, 0.0f, specSpread);
        payload.coneWidth = nextCone.width;
        payload.coneSpreadAngle = nextCone.spreadAngle;
    }
    else
    {
        if (payload.depth == 0u)
        {
            payload.primaryIsSpecular = false;
        }

        const float3 effectiveAlbedo = (frontFace && pbr.coatWeight > 0.0f)
            ? pbr_coat_darkening(pbr.albedo, pbr.coatWeight, pbr.coatIOR, pbr.coatDarkening)
            : pbr.albedo;
        const float3 sssTint = pbr.subsurfaceWeight > 0.0f
            ? lerp(float3(1.0f), pbr.subsurfaceColor, saturate(pbr.subsurfaceWeight))
            : float3(1.0f);
        const float3 kD = (1.0f - pbr.metalness) * saturate(float3(1.0f) - baseF) / max(1.0f - baseSpecWeight, 1e-4f);
        payload.throughput *= coatTint * effectiveAlbedo * kD * sssTint;
        payload.direction = random_sample_cosine_hemisphere(N, random_uniform_2d(payload.seed));
        payload.origin = positionWS + N * 1e-3f;
        const float diffuseBounceSpread = 0.25f;
        const ray_cone nextCone = ray_cone_bounce(coneAtHit, 0.0f, diffuseBounceSpread);
        payload.coneWidth = nextCone.width;
        payload.coneSpreadAngle = nextCone.spreadAngle;
    }

    if (payload.depth >= 2u)
    {
        const float rrMinProbability = 0.1f;
        const float p =
            clamp(max(payload.throughput.r, max(payload.throughput.g, payload.throughput.b)), rrMinProbability, 0.95f);

        if (random_uniform_1d(payload.seed) > p)
        {
            payload.done = true;
            return;
        }

        payload.throughput /= p;
    }

    // Limit opaque bounces independently so transmissive glass still gets the full 8-bounce budget.
    static const uint g_MaxOpaqueBounces = 4u;
    if (pick < wCoat + wSpec || pick >= wCoat + wSpec + wTrans)
    {
        ++payload.opaqueBounces;
        if (payload.opaqueBounces >= g_MaxOpaqueBounces)
        {
            payload.done = true;
        }
    }
}
