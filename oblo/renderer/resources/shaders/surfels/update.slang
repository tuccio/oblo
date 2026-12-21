import ecs.entity;
import ecs.entity_set;
import renderer.config;
import renderer.geometry.barycentric;
import renderer.instances;
import renderer.meshes.mesh_attributes;
import renderer.meshes.mesh_handle;
import renderer.meshes.mesh_indices;
import renderer.meshes.mesh_table;
import renderer.transform;
import renderer.utility.hash_map;
import surfels.surfel_data;
import visibility.visibility_buffer;

[[vk::binding(SURFEL_DATA_BINDING, 0)]] RWStructuredBuffer<surfel_data> b_SurfelsData;
[[vk::binding(SURFEL_SPAWN_DATA_BINDING, 0)]] RWStructuredBuffer<surfel_spawn_data> b_SurfelsSpawnData;
[[vk::binding(SURFEL_STACK_BINDING, 0)]] RWByteAddressBuffer b_SurfelsStack;
[[vk::binding(SURFEL_GRID_BINDING, 0)]] RWByteAddressBuffer b_SurfelsGrid;
[[vk::binding(SURFEL_GRID_HASH_BINDING, 0)]] RWByteAddressBuffer b_SurfelsGridHashMap;
[[vk::binding(SURFEL_LIGHT_ESTIMATOR_DATA_BINDING, 0)]] StructuredBuffer<surfel_light_estimator_data> b_SurfelsLightEstimator;
[[vk::binding(SURFEL_LAST_USAGE_BINDING, 0)]] StructuredBuffer<uint> b_SurfelsLastUsage;

#ifdef SURFEL_METRICS_ENABLED
[[vk::binding(SURFEL_METRICS_BINDING, 0)]] RWStructuredBuffer<surfel_metrics> b_SurfelsMetrics;
#endif

struct push_constants
{
    float3 cameraCentroid;
    uint maxSurfels;
    uint currentTimestamp;
};

[[vk::push_constant]] push_constants c_PushConstants;

void stack_free(uint surfelId)
{
    int newIndex;
    b_SurfelsStack.InterlockedAdd(0u, 1, newIndex);
    b_SurfelsStack.Store<uint>(surfel_stack_entry_offset(uint(newIndex)), surfelId);
}

void surfel_kill(uint surfelId)
{
#ifdef SURFEL_METRICS_ENABLED
    InterlockedAdd(b_SurfelsMetrics[0].surfelsKilled, 1u);
#endif
    b_SurfelsData[surfelId] = surfel_data_invalid();
    b_SurfelsSpawnData[surfelId] = surfel_spawn_data_invalid();
    stack_free(surfelId);
}

void commit_to_grid(surfel_grid_header gridHeader, uint hashMask, int3 cell)
{
    const uint hash = surfel_grid_cell_hash(gridHeader, cell);

    for (uint i = 0u; i < SURFEL_HASH_MAX_PROBES; ++i)
    {
        const uint cellIndex = hash_map_index_probe(hash, i, hashMask);
        uint prevId;
        b_SurfelsGridHashMap.InterlockedCompareExchange(surfel_hash_entry_offset(cellIndex) + 4u, HASH_MAP_EMPTY_ID, hash, prevId);

        if (prevId == HASH_MAP_EMPTY_ID || prevId == hash)
        {
            uint unused;
            b_SurfelsGrid.InterlockedAdd(surfel_grid_cell_offset(cellIndex), 1u, unused);
#ifdef SURFEL_METRICS_ENABLED
            InterlockedAdd(b_SurfelsMetrics[0].hashAcquireSuccess, 1u);
            InterlockedAdd(b_SurfelsMetrics[0].hashCollisions, i);
#endif
            return;
        }
    }

#ifdef SURFEL_METRICS_ENABLED
    InterlockedAdd(b_SurfelsMetrics[0].hashFailures, 1u);
#endif
}

[shader("compute")]
[numthreads(OBLO_SUBGROUP_SIZE, 1, 1)]
void main(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    const uint surfelId = dispatchThreadId.x;

    if (surfelId >= c_PushConstants.maxSurfels)
    {
        return;
    }

    const surfel_spawn_data surfel = b_SurfelsSpawnData[surfelId];

    if (!surfel_spawn_data_is_alive(surfel))
    {
        return;
    }

    ecs_entity_set_entry entitySetEntry;

    if (!ecs_entity_set_try_find(surfel.entity, entitySetEntry))
    {
        surfel_kill(surfelId);
        return;
    }

    const uint lastUsage = b_SurfelsLastUsage[surfelId];
    const int available = b_SurfelsStack.Load<int>(0u);
    const float availableRatio = clamp(float(max(available, 0)) / float(c_PushConstants.maxSurfels), 0.0f, 1.0f);
    const uint inactiveKillThreshold =
        uint(lerp(float(SURFEL_INACTIVE_KILL_THRESHOLD_MIN), float(SURFEL_INACTIVE_KILL_THRESHOLD_MAX), availableRatio));

    if (c_PushConstants.currentTimestamp - lastUsage > inactiveKillThreshold)
    {
        surfel_kill(surfelId);
        return;
    }

    visibility_buffer_data vb;
    visibility_buffer_parse_instance_ids(entitySetEntry.globalInstanceId, vb);
    visibility_buffer_parse_meshlet_ids(surfel.packedMeshletAndTriangleId, vb);

    const mesh_handle mesh = get_instance_data(vb.instanceTableId, MeshHandles, vb.instanceId);
    const transform xform = get_instance_data(vb.instanceTableId, TransformBuffer, vb.instanceId);

    const mesh_table meshTable = mesh_table_fetch(mesh);
    const uint3 vertexIndices = mesh_get_meshlet_indices(meshTable, mesh, vb.meshletId, vb.meshletTriangleId);

    float3 triangleWS[3];
    float3 triangleNormal[3];

    [unroll]
    for (uint i = 0u; i < 3u; ++i)
    {
        const uint vertexId = vertexIndices[i];
        triangleWS[i] = mul(xform.localToWorld, float4(mesh_get_position(meshTable, vertexId), 1.0f)).xyz;
        triangleNormal[i] = mesh_get_normal(meshTable, vertexId);
    }

    barycentric_coords bc;
    bc.lambda = float3(surfel.barycentricU, surfel.barycentricV, 1.0f - surfel.barycentricU - surfel.barycentricV);

    const float3 positionWS = barycentric_interpolate(bc, triangleWS);
    const float3 N = normalize(barycentric_interpolate(bc, triangleNormal));
    const float3 normalWS = normalize(mul((float3x3)xform.normalMatrix, N));

    const surfel_grid_header gridHeader = b_SurfelsGrid.Load<surfel_grid_header>(0u);
    const float radius = surfel_estimate_radius(gridHeader, c_PushConstants.cameraCentroid, positionWS);

    const uint maxRays = SURFEL_MAX_RAYS_PER_SURFEL;
    const uint framesAlive = c_PushConstants.currentTimestamp - surfel.spawnTimestamp;
    uint numRequestedRays;

    if (framesAlive < 1u)
    {
        numRequestedRays = maxRays;
#ifdef SURFEL_METRICS_ENABLED
        if (framesAlive == 0u)
        {
            InterlockedAdd(b_SurfelsMetrics[0].surfelsSpawned, 1u);
        }
#endif
    }
    else
    {
        const surfel_data prev = b_SurfelsData[surfelId];
        const float orientationFactor = (1.0f - dot(normalWS, prev.normalWS)) * 0.5f;
        const uint numRaysOrientation = uint(orientationFactor * float(maxRays));

        const float3 dx = prev.positionWS - positionWS;
        const float translationFactor = min(1.0f, sqrt(dot(dx, dx)));
        const uint numRaysTranslation = uint(translationFactor * float(maxRays));

        const float inconsistencyFactor = max(0.0f, b_SurfelsLightEstimator[surfelId].inconsistency - 0.15f);
        const uint numRaysInconsistency = uint(inconsistencyFactor * float(maxRays));

        numRequestedRays = min(maxRays, max(1u, numRaysOrientation + numRaysTranslation + numRaysInconsistency));
    }

    surfel_data updated;
    updated.positionWS = positionWS;
    updated.radius = radius;
    updated.normalWS = normalWS;
    updated.requestedRays = numRequestedRays;
    b_SurfelsData[surfelId] = updated;

    const uint hashMask = b_SurfelsGridHashMap.Load<uint>(0u);
    const float3 coordsMin = positionWS - radius * SURFEL_SHARING_SCALE;
    const float3 coordsMax = positionWS + radius * SURFEL_SHARING_SCALE;
    const int3 cellMin = surfel_grid_find_cell(gridHeader, coordsMin);
    const int3 cellMax = surfel_grid_find_cell(gridHeader, coordsMax);
    uint multiplicity = 0u;

    for (int x = cellMin.x; x <= cellMax.x; ++x)
    {
        for (int y = cellMin.y; y <= cellMax.y; ++y)
        {
            for (int z = cellMin.z; z <= cellMax.z; ++z)
            {
                const int3 neighboringCell = int3(x, y, z);
                if (surfel_grid_has_cell(gridHeader, neighboringCell))
                {
                    commit_to_grid(gridHeader, hashMask, neighboringCell);
                    ++multiplicity;
                }
            }
        }
    }

#ifdef SURFEL_METRICS_ENABLED
    InterlockedAdd(b_SurfelsMetrics[0].surfelsAlive, 1u);
    if (multiplicity > SURFEL_EXPECTED_MULTIPLICITY)
    {
        InterlockedAdd(b_SurfelsMetrics[0].surfelsMultiplicityFailures, 1u);
    }
#endif
}
