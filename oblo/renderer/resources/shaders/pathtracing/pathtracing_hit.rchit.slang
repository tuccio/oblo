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
        RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_SKIP_CLOSEST_HIT_SHADER,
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

    if (payload.depth == 0u)
    {
        payload.primaryAlbedo = pbr.albedo;
        payload.primaryEmissive = pbr.emissive;
        payload.primaryPositionWS = positionWS;
        payload.primaryNormalWS = normalWS;
        payload.primaryRoughness = pbr.roughness;
        payload.primaryHit = true;
    }
    else if (payload.depth == 1u)
    {
        payload.hitDistance = RayTCurrent();
    }

    const float3 diffuseAlbedo = payload.depth == 0u ? float3(1.0f) : pbr.albedo;

    if (b_LightConfig.lightsCount > 0u)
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
            const float cosTheta = max(dot(normalWS, L), 0.0f);
            const float3 f = diffuseAlbedo / FLOAT_PI;
            const float pdfLight = 1.0f / float(b_LightConfig.lightsCount);
            const float pdfBsdf = cosTheta / FLOAT_PI;
            const float w = mis_power_heuristic(pdfLight, pdfBsdf);

            payload.radiance +=
                payload.throughput * f * lightIntensity * cosTheta * w * float(b_LightConfig.lightsCount);
        }
    }

    if (payload.depth > 0u)
    {
        payload.radiance += min(float3(10.0f), payload.throughput * pbr.emissive);
    }

    payload.throughput *= diffuseAlbedo;

    const float rrMinProbability = 0.05f;
    const float p =
        clamp(max(payload.throughput.r, max(payload.throughput.g, payload.throughput.b)), rrMinProbability, 1.0f);

    if (random_uniform_1d(payload.seed) > p)
    {
        payload.done = true;
        return;
    }

    const float diffuseBounceSpread = 0.25f;
    const ray_cone nextCone = ray_cone_bounce(cone, RayTCurrent(), diffuseBounceSpread);
    payload.coneWidth = nextCone.width;
    payload.coneSpreadAngle = nextCone.spreadAngle;

    payload.throughput /= p;
    payload.direction = random_sample_cosine_hemisphere(normalWS, random_uniform_2d(payload.seed));
    payload.origin = positionWS;
}
