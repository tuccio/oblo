import renderer.geometry.barycentric;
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
import surfels.surfel_data;

[[vk::binding(0, 0)]] ConstantBuffer<light_config> b_LightConfig;
[[vk::binding(1, 0)]] StructuredBuffer<light_data> b_LightData;
[[vk::binding(11, 0)]] RaytracingAccelerationStructure u_SceneTLAS;

[[vk::binding(SURFEL_DATA_BINDING, 0)]] StructuredBuffer<surfel_data> b_SurfelsData;
[[vk::binding(SURFEL_GRID_BINDING, 0)]] StructuredBuffer<uint> b_SurfelsGrid;
[[vk::binding(SURFEL_GRID_HASH_BINDING, 0)]] StructuredBuffer<uint> b_SurfelsGridHashMap;
[[vk::binding(SURFEL_GRID_DATA_BINDING, 0)]] StructuredBuffer<uint> b_SurfelsGridData;
[[vk::binding(SURFEL_LIGHTING_DATA_IN_BINDING, 0)]] StructuredBuffer<surfel_lighting_data> b_InSurfelsLighting;
[[vk::binding(SURFEL_LAST_USAGE_BINDING, 0)]] RWStructuredBuffer<uint> b_SurfelsLastUsage;

#ifdef SURFEL_METRICS_ENABLED
[[vk::binding(SURFEL_METRICS_BINDING, 0)]] RWStructuredBuffer<surfel_metrics> b_SurfelsMetrics;
#endif

struct color_payload
{
    float3 hitColor;
};

struct shadow_payload
{
    bool isShadowed;
};

bool find_grid_entry(surfel_grid_header header, uint hashMask, int3 cell, out uint outIndex)
{
    const uint hash = surfel_grid_cell_hash(header, cell);

    for (uint i = 0u; i < SURFEL_HASH_MAX_PROBES; ++i)
    {
        const uint cellIndex = hash_map_index_probe(hash, i, hashMask);
        const hash_map_entry entry = surfel_hash_entry_load(b_SurfelsGridHashMap, cellIndex);

        bool keepSearching;
        if (hash_map_try_find(entry, hash, keepSearching))
        {
            outIndex = cellIndex;
            return true;
        }

        if (!keepSearching)
        {
            break;
        }
    }

    outIndex = 0u;
    return false;
}

float3 calculate_surfel_gi(float3 position, float3 normal)
{
    float3 irradiance = float3(0.0f);
    float weightSum = 0.0f;
    const surfel_grid_header header = surfel_grid_header_load(b_SurfelsGrid);
    const int3 cell = surfel_grid_find_cell(header, position);

    if (surfel_grid_has_cell(header, cell))
    {
        const uint hashMask = b_SurfelsGridHashMap[0u];
        uint cellIndex;

        if (!find_grid_entry(header, hashMask, cell, cellIndex))
        {
            return irradiance;
        }

        float3 allSum = float3(0.0f);
        float allWeightSum = 0.0f;

        const surfel_grid_cell gridCell = surfel_grid_cell_load(b_SurfelsGrid, cellIndex);

        for (surfel_grid_cell_iterator it = surfel_grid_cell_iterator_begin(gridCell);
             surfel_grid_cell_iterator_has_next(it);
             surfel_grid_cell_iterator_advance(it))
        {
            const uint surfelId = b_SurfelsGridData[surfel_grid_data_word(it.index)];
            const surfel_data surfel = b_SurfelsData[surfelId];
            const surfel_lighting_data surfelLight = b_InSurfelsLighting[surfelId];

            const float3 pToS = surfel.positionWS - position;
            const float distance2 = dot(pToS, pToS);
            const float maxInfluenceDistance2 = max(1e-6f, SURFEL_SHARING_SCALE2 * surfel.radius * surfel.radius);

            const float angleWeight = max(dot(surfel.normalWS, normal), 0.0f);
            const float distanceWeight = max(0.0f, 1.0f - distance2 / maxInfluenceDistance2);
            const float samplesWeight = smoothstep(0.0f, 1.0f, min(float(surfelLight.numSamples) / 32.0f, 1.0f));
            const float weight = angleWeight * distanceWeight * samplesWeight;

            weightSum += weight;
            irradiance += weight * surfelLight.irradiance;

            const float fallbackWeight = angleWeight * samplesWeight;
            allSum += fallbackWeight * surfelLight.irradiance;
            allWeightSum += fallbackWeight;

            if (distanceWeight > 1e-5f && angleWeight > 1e-5f)
            {
                const uint usageTimestamp = header.currentTimestamp > SURFEL_SECONDARY_USAGE_PRIORITY_PENALTY
                    ? header.currentTimestamp - SURFEL_SECONDARY_USAGE_PRIORITY_PENALTY
                    : 0u;
                if (b_SurfelsLastUsage[surfelId] < usageTimestamp)
                {
                    uint unused;
                    InterlockedMax(b_SurfelsLastUsage[surfelId], usageTimestamp, unused);
                }
            }
        }

        const float3 weightedAvg = weightSum < 1e-1f ? float3(0.0f) : irradiance / weightSum;

        if (weightSum < 1.0f)
        {
            const float3 gridAvg = allWeightSum <= 0.0f ? float3(0.0f) : allSum / allWeightSum;
            irradiance = lerp(gridAvg, weightedAvg, weightSum);
        }
        else
        {
            irradiance = weightedAvg;
        }
    }

    return irradiance;
}

[shader("closesthit")]
void main(inout color_payload payload, in BuiltInTriangleIntersectionAttributes attribs)
{
    uint instanceTableId;
    uint instanceId;
    instance_parse_global_id(InstanceID(), instanceTableId, instanceId);

    const mesh_handle mesh = get_instance_data(instanceTableId, MeshHandles, instanceId);
    const gpu_material material = get_instance_data(instanceTableId, Materials, instanceId);

    barycentric_coords bc;
    bc.lambda = float3(1.0f - attribs.barycentrics.x - attribs.barycentrics.y,
        attribs.barycentrics.x,
        attribs.barycentrics.y);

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
    const float3 normalWS = normalize(mul(normal, (float3x3)WorldToObject3x4()));

    const pbr_material pbr = pbr_extract_parameters(material, uv0, float2(0.0f), float2(0.0f));
    const float3 viewWS = -WorldRayDirection();
    float3 reflected = float3(0.0f);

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

        TraceRay(u_SceneTLAS, RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_SKIP_CLOSEST_HIT_SHADER, 0xff, 0, 0, 1, ray, shadow);

#ifdef SURFEL_METRICS_ENABLED
        InterlockedAdd(b_SurfelsMetrics[0].shadowRayCasts, 1u);
#endif

        reflected += (shadow.isShadowed ? 0.0f : 1.0f) * contribution * brdf;
    }

    const float3 giContribution = calculate_surfel_gi(positionWS, normalWS);
    reflected += giContribution * pbr_brdf_diffuse(normalWS, viewWS, normalWS, pbr);

    payload.hitColor = reflected + pbr.emissive;
}
