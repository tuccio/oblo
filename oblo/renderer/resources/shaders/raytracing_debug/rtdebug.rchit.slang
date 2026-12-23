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
import renderer.shading.pbr;
import renderer.shading.pbr_utility;

[[vk::binding(0, 0)]]
ConstantBuffer<light_config> b_LightConfig;
[[vk::binding(1, 0)]]
StructuredBuffer<light_data> b_LightData;
[[vk::binding(11, 0)]]
RaytracingAccelerationStructure u_SceneTLAS;

struct color_payload
{
    float3 hitColor;
    float coneWidth;
    float coneSpreadAngle;
};

struct shadow_payload
{
    bool isShadowed;
};

[shader("closesthit")]
void main(inout color_payload payload, in BuiltInTriangleIntersectionAttributes attribs)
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

    float3 reflected = float3(0.0f);
    const float3 viewWS = normalize(WorldRayOrigin() - positionWS);

    for (uint lightIndex = 0u; lightIndex < b_LightConfig.lightsCount; ++lightIndex)
    {
        const light_data light = b_LightData[lightIndex];
        float3 L;
        const float3 contribution = light_contribution(light, positionWS, L);
        const float3 brdf = pbr_brdf_diffuse(normalWS, viewWS, L, pbr);

        RayDesc ray;
        ray.Origin = positionWS;
        ray.Direction = L;
        ray.TMin = 1e-2f;
        ray.TMax = light.type != uint(light_type.directional) ? length(light.position - positionWS) : 1e6f;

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

        reflected += (shadow.isShadowed ? 0.0f : 1.0f) * contribution * brdf;
    }

    payload.hitColor = reflected + pbr.emissive;
}
