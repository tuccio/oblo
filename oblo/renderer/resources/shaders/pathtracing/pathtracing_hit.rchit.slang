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

float mis_power_heuristic(float a, float b)
{
    const float a2 = a * a;
    const float b2 = b * b;
    return a2 / (a2 + b2);
}

bool raytrace_visibility(float3 positionWS, float3 L, float tMax)
{
    RayDesc ray;
    ray.Origin = positionWS;
    ray.Direction = L;
    ray.TMin = 1e-2f;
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

    const float3 positionWS = mul(ObjectToWorld3x4(), float4(position, 1.0f));
    const float3 normalWS = normalize(mul(normal, (float3x3) WorldToObject3x4()));

    const float3 p0WS = mul(ObjectToWorld3x4(), float4(trianglePosition[0], 1.0f));
    const float3 p1WS = mul(ObjectToWorld3x4(), float4(trianglePosition[1], 1.0f));
    const float3 p2WS = mul(ObjectToWorld3x4(), float4(trianglePosition[2], 1.0f));

    ray_cone cone;
    cone.width = payload.coneWidth;
    cone.spreadAngle = payload.coneSpreadAngle;
    const ray_cone coneAtHit = ray_cone_propagate(cone, RayTCurrent());
    const float lodBase = ray_cone_compute_lod_base(coneAtHit,
        WorldRayDirection(),
        normalWS,
        p0WS,
        p1WS,
        p2WS,
        triangleUV0[0],
        triangleUV0[1],
        triangleUV0[2]);

    const pbr_material pbr = pbr_extract_parameters_lod(material, uv0, lodBase);

    const float3 rayDir = WorldRayDirection();
    const bool frontFace = dot(normalWS, -rayDir) >= 0.0f;
    const float3 N = frontFace ? normalWS : -normalWS;
    const float3 V = -rayDir;
    const float NdotV = max(dot(N, V), 1e-5f);

    if (payload.depth == 0u)
    {
        payload.primaryAlbedo = pbr.albedo;
        payload.primaryEmissive = pbr.emissive;
        payload.primaryPositionWS = positionWS;
        payload.primaryNormalWS = N;
        payload.primaryRoughness = pbr.roughness;
        payload.primaryHit = true;
    }
    else if (payload.depth == 1u)
    {
        payload.hitDistance = RayTCurrent();
    }

    // Apply Beer-Lambert absorption when exiting a transmissive dielectric medium.
    if (!frontFace && pbr.transmissionWeight > 0.0f)
    {
        const float3 absorption = max(float3(1.0f) - pbr.albedo, float3(0.0f));
        payload.throughput *= exp(-absorption * RayTCurrent() * 2.0f);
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

        const bool isVisible =
            (light.flags & uint(light_flags.shadow_caster)) == 0u || raytrace_visibility(positionWS, L, maxDistance);

        if (isVisible)
        {
            const float cosTheta = max(dot(N, L), 0.0f);
            // Evaluate the full OpenPBR BRDF (base + coat + coatColor + fuzz + thin-film).
            // At depth 0, pathtracing_composite multiplies by primaryAlbedo for diffuse NRD demodulation.
            pbr_material evalPbr = pbr;
            if (payload.depth == 0u)
            {
                evalPbr.albedo = float3(1.0f);
            }

            const float3 brdf = pbr_brdf(N, V, L, evalPbr);
            const float pdfLight = 1.0f / float(b_LightConfig.lightsCount);
            const float pdfBsdf = max(cosTheta / FLOAT_PI, 1e-4f);
            const float w = mis_power_heuristic(pdfLight, pdfBsdf);

            payload.radiance += payload.throughput * brdf * lightIntensity * w * float(b_LightConfig.lightsCount);
        }
    }

    if (payload.depth > 0u)
    {
        payload.radiance += min(float3(10.0f), payload.throughput * pbr.emissive);
    }

    // Dielectric refraction / transmission with Snell's law + Total Internal Reflection (TIR).
    if (pbr.transmissionWeight > 0.0f)
    {
        const float eta = frontFace ? (1.0f / max(pbr.ior, 1.0f)) : max(pbr.ior, 1.0f);
        const float fresnel = pbr_fresnel_schlick(NdotV, pbr_f0(pbr.ior));
        const float3 refrDir = refract(rayDir, N, eta);
        const bool tir = dot(refrDir, refrDir) < 1e-4f;

        if (tir || random_uniform_1d(payload.seed) < fresnel)
        {
            payload.direction = normalize(reflect(rayDir, N));
            payload.origin = positionWS + N * 1e-3f;
        }
        else
        {
            payload.direction = normalize(refrDir);
            payload.origin = positionWS - N * 1e-3f;
        }

        const float specSpread = max(pbr.roughness * pbr.roughness * 0.5f, 0.01f);
        const ray_cone nextCone = ray_cone_bounce(cone, RayTCurrent(), specSpread);
        payload.coneWidth = nextCone.width;
        payload.coneSpreadAngle = nextCone.spreadAngle;
        return;
    }

    const float3 bounceAlbedo = payload.depth == 0u ? float3(1.0f) : pbr.albedo;
    const float coatF = pbr.coatWeight > 0.0f ? pbr_fresnel_schlick(NdotV, pbr_f0(pbr.coatIOR)) * pbr.coatWeight : 0.0f;
    const float3 baseF0 = lerp(float3(pbr_f0(pbr.ior)), pbr.albedo, pbr.metalness);
    const float baseSpecProb = max(pbr_fresnel_schlick(NdotV, max(max(baseF0.x, baseF0.y), baseF0.z)), pbr.metalness);
    const float specProb = clamp(max(coatF, baseSpecProb), 0.05f, 0.95f);

    if (random_uniform_1d(payload.seed) < specProb)
    {
        const bool pickCoat = pbr.coatWeight > 0.0f && random_uniform_1d(payload.seed) < clamp(coatF / specProb, 0.0f, 1.0f);
        const float bounceRoughness = clamp(pickCoat ? pbr.coatRoughness : pbr.roughness, 0.02f, 1.0f);
        const float3 H = random_sample_ggx_vndf_normal(N, V, bounceRoughness, random_uniform_2d(payload.seed));
        float3 reflDir = reflect(-V, H);
        if (dot(reflDir, N) <= 0.0f)
        {
            reflDir = reflect(-V, N);
        }

        const float3 tint = pickCoat ? float3(1.0f) : lerp(float3(1.0f), pbr.albedo, pbr.metalness);
        payload.throughput *= tint;
        payload.direction = normalize(reflDir);
        const float bounceSpread = bounceRoughness * bounceRoughness * 0.5f;
        const ray_cone nextCone = ray_cone_bounce(cone, RayTCurrent(), bounceSpread);
        payload.coneWidth = nextCone.width;
        payload.coneSpreadAngle = nextCone.spreadAngle;
    }
    else
    {
        const float3 sssTint = pbr.subsurfaceWeight > 0.0f
            ? lerp(float3(1.0f), pbr.subsurfaceColor, saturate(pbr.subsurfaceWeight))
            : float3(1.0f);
        payload.throughput *= bounceAlbedo * sssTint;
        payload.direction = random_sample_cosine_hemisphere(N, random_uniform_2d(payload.seed));
        const float diffuseBounceSpread = 0.25f;
        const ray_cone nextCone = ray_cone_bounce(cone, RayTCurrent(), diffuseBounceSpread);
        payload.coneWidth = nextCone.width;
        payload.coneSpreadAngle = nextCone.spreadAngle;
    }

    const float rrMinProbability = 0.05f;
    const float p =
        clamp(max(payload.throughput.r, max(payload.throughput.g, payload.throughput.b)), rrMinProbability, 1.0f);

    if (random_uniform_1d(payload.seed) > p)
    {
        payload.done = true;
        return;
    }

    payload.throughput /= p;
    payload.origin = positionWS + N * 1e-3f;
}
