import renderer.alpha_mask;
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
import renderer.utility.hash_map;
import surfels.contribution;
import surfels.surfel_data;

[[vk::binding(0, 0)]]
ConstantBuffer<light_config> b_LightConfig;
[[vk::binding(1, 0)]]
StructuredBuffer<light_data> b_LightData;
[[vk::binding(11, 0)]]
RaytracingAccelerationStructure u_SceneTLAS;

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

#ifdef SURFEL_METRICS_ENABLED
[[vk::binding(SURFEL_METRICS_BINDING, 0)]]
RWStructuredBuffer<surfel_metrics> b_SurfelsMetrics;
#endif

struct color_payload
{
    float3 hitColor;
    float coneWidth;
    float coneSpreadAngle;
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
    const float3 viewWS = -WorldRayDirection();
    float3 reflected = float3(0.0f);

    for (uint lightIndex = 0u; lightIndex < b_LightConfig.lightsCount; ++lightIndex)
    {
        const light_data light = b_LightData[lightIndex];
        float3 L;
        const float3 contribution = light_contribution(light, positionWS, L);

        if (dot(normalWS, L) <= 0.0f || max(max(contribution.x, contribution.y), contribution.z) <= 0.0f)
        {
            continue;
        }

        const float3 brdf = pbr_brdf_diffuse(normalWS, viewWS, L, pbr);

        RayDesc ray;
        ray.Origin = positionWS;
        ray.Direction = L;
        ray.TMin = 1e-2f;
        ray.TMax = light.type != uint(light_type.directional) ? length(light.position - positionWS) : 1e6f;

        RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_SKIP_CLOSEST_HIT_SHADER> query;
        query.TraceRayInline(u_SceneTLAS, RAY_FLAG_NONE, 0xff, ray);

        while (query.Proceed())
        {
            if (query.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE &&
                alpha_mask_accept_hit(query.CandidateInstanceID(),
                    query.CandidatePrimitiveIndex(),
                    query.CandidateTriangleBarycentrics()))
            {
                query.CommitNonOpaqueTriangleHit();
            }
        }

        const bool isShadowed = query.CommittedStatus() == COMMITTED_TRIANGLE_HIT;

#ifdef SURFEL_METRICS_ENABLED
        InterlockedAdd(b_SurfelsMetrics[0].shadowRayCasts, 1u);
#endif

        reflected += (isShadowed ? 0.0f : 1.0f) * contribution * brdf;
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

    payload.hitColor = reflected + pbr.emissive;
}
