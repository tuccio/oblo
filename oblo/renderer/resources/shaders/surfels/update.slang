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
import renderer.utility.compute_utility;
import renderer.utility.hash_map;
import surfels.surfel_data;
import visibility.visibility_buffer;

[[vk::binding(SURFEL_DATA_BINDING, 0)]]
RWStructuredBuffer<surfel_data> b_SurfelsData;
[[vk::binding(SURFEL_SPAWN_DATA_BINDING, 0)]]
RWStructuredBuffer<surfel_spawn_data> b_SurfelsSpawnData;
[[vk::binding(SURFEL_STACK_BINDING, 0)]]
RWStructuredBuffer<uint> b_SurfelsStack;
[[vk::binding(SURFEL_STACK_COUNTER_BINDING, 0)]]
RWStructuredBuffer<int> b_SurfelsStackCounter;
[[vk::binding(SURFEL_GRID_BINDING, 0)]]
RWStructuredBuffer<surfel_grid_cell> b_SurfelsGrid;
[[vk::binding(SURFEL_GRID_HEADER_BINDING, 0)]]
StructuredBuffer<surfel_grid_header> b_SurfelsGridHeader;
[[vk::binding(SURFEL_GRID_HASH_BINDING, 0)]]
RWStructuredBuffer<hash_map_entry> b_SurfelsGridHashMap;
[[vk::binding(SURFEL_LIGHT_ESTIMATOR_DATA_BINDING, 0)]]
StructuredBuffer<surfel_light_estimator_data> b_SurfelsLightEstimator;
[[vk::binding(SURFEL_LAST_USAGE_BINDING, 0)]]
StructuredBuffer<uint> b_SurfelsLastUsage;
[[vk::binding(SURFEL_METRICS_BINDING, 0)]]
RWStructuredBuffer<surfel_metrics> b_SurfelsMetrics;

struct push_constants
{
    float3 cameraCentroid;
    uint maxSurfels;
    uint currentTimestamp;
};

[[vk::push_constant]]
push_constants c_PushConstants;

void stack_free(uint surfelId)
{
    int newIndex;
    InterlockedAdd(b_SurfelsStackCounter[0], 1, newIndex);
    b_SurfelsStack[uint(newIndex)] = surfelId;
}

void surfel_kill<let MetricsEnabled : bool>(uint surfelId)
{
    if (MetricsEnabled)
    {
        InterlockedAdd(b_SurfelsMetrics[0].surfelsKilled, 1u);
    }

    b_SurfelsData[surfelId] = surfel_data_invalid();
    b_SurfelsSpawnData[surfelId] = surfel_spawn_data_invalid();
    stack_free(surfelId);
}

void commit_to_grid<let MetricsEnabled : bool>(surfel_grid_header gridHeader, int3 cell)
{
    const uint hash = surfel_grid_cell_hash(gridHeader, cell);

    for (uint i = 0u; i < SURFEL_HASH_MAX_PROBES; ++i)
    {
        const uint cellIndex = hash_map_index_probe(hash, i, gridHeader.hashMask);
        uint prevId;
        InterlockedCompareExchange(b_SurfelsGridHashMap[cellIndex].id, HASH_MAP_EMPTY_ID, hash, prevId);

        if (prevId == HASH_MAP_EMPTY_ID || prevId == hash)
        {
            uint unused;
            InterlockedAdd(b_SurfelsGrid[cellIndex].surfelsCount, 1u, unused);
            if (MetricsEnabled)
            {
                InterlockedAdd(b_SurfelsMetrics[0].hashAcquireSuccess, 1u);
                InterlockedAdd(b_SurfelsMetrics[0].hashCollisions, i);
            }
            return;
        }
    }

    if (MetricsEnabled)
    {
        InterlockedAdd(b_SurfelsMetrics[0].hashFailures, 1u);
    }
}

void update_dispatch<let MetricsEnabled : bool>(uint3 dispatchThreadId)
{
    const uint surfelId = calculate_global_invocation_index(dispatchThreadId, uint3(oblo.subgroup_size, 1u, 1u));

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
        surfel_kill<MetricsEnabled>(surfelId);
        return;
    }

    const uint lastUsage = b_SurfelsLastUsage[surfelId];
    const int available = b_SurfelsStackCounter[0];
    const float availableRatio = clamp(float(max(available, 0)) / float(c_PushConstants.maxSurfels), 0.0f, 1.0f);
    const uint inactiveKillThreshold = uint(
        lerp(float(SURFEL_INACTIVE_KILL_THRESHOLD_MIN), float(SURFEL_INACTIVE_KILL_THRESHOLD_MAX), availableRatio));

    if (c_PushConstants.currentTimestamp - lastUsage > inactiveKillThreshold)
    {
        surfel_kill<MetricsEnabled>(surfelId);
        return;
    }

    visibility_buffer_data vb;
    visibility_buffer_parse_instance_ids(entitySetEntry.globalInstanceId, vb);
    visibility_buffer_parse_meshlet_ids(surfel.packedMeshletAndTriangleId, vb);

    const mesh_handle mesh = get_instance_data(vb.instanceTableId, MeshHandles, vb.instanceId);
    transform* xform = get_instance_data_ptr(vb.instanceTableId, TransformBuffer, vb.instanceId);

    const mesh_table meshTable = mesh_table_fetch(mesh);
    const uint3 vertexIndices = mesh_get_meshlet_indices(meshTable, mesh, vb.meshletId, vb.meshletTriangleId);

    float3 triangleWS[3];
    float3 triangleNormal[3];

    [unroll]
    for (uint i = 0u; i < 3u; ++i)
    {
        const uint vertexId = vertexIndices[i];
        triangleWS[i] = mul(xform->localToWorld, float4(mesh_get_position(meshTable, vertexId), 1.0f)).xyz;
        triangleNormal[i] = mesh_get_normal(meshTable, vertexId);
    }

    barycentric_coords bc;
    bc.lambda = float3(surfel.barycentricU, surfel.barycentricV, 1.0f - surfel.barycentricU - surfel.barycentricV);

    const float3 positionWS = barycentric_interpolate(bc, triangleWS);
    const float3 N = normalize(barycentric_interpolate(bc, triangleNormal));
    const float3 normalWS = normalize(mul((float3x3) xform->normalMatrix, N));

    const surfel_grid_header gridHeader = b_SurfelsGridHeader[0];
    const float radius = surfel_estimate_radius(gridHeader, c_PushConstants.cameraCentroid, positionWS);

    const uint maxRays = SURFEL_MAX_RAYS_PER_SURFEL;
    const uint framesAlive = c_PushConstants.currentTimestamp - surfel.spawnTimestamp;
    uint numRequestedRays;

    if (framesAlive < 1u)
    {
        numRequestedRays = maxRays;
        if (MetricsEnabled && framesAlive == 0u)
        {
            InterlockedAdd(b_SurfelsMetrics[0].surfelsSpawned, 1u);
        }
    }
    else
    {
        const surfel_data prev = b_SurfelsData[surfelId];
        const float orientationFactor = (1.0f - dot(normalWS, prev.normalWS)) * 0.5f;
        const uint numRaysOrientation = uint(orientationFactor * float(maxRays));

        const float3 dx = prev.positionWS - positionWS;
        const float translationFactor = min(1.0f, sqrt(dot(dx, dx)));
        const uint numRaysTranslation = uint(translationFactor * float(maxRays));

        const surfel_light_estimator_data estimator = b_SurfelsLightEstimator[surfelId];
        const float inconsistencyFactor = max(0.0f, estimator.inconsistency - 0.15f);
        const uint numRaysInconsistency = uint(inconsistencyFactor * float(maxRays));

        // High-variance surfels have low relativeDiff/inconsistency because dev is large;
        // redistribute extra rays toward them using coefficient of variation (dev / shortTermMean).
        const float3 luma = float3(0.299f, 0.587f, 0.114f);
        const float lumDev = dot(luma, sqrt(max(float3(0.0f), estimator.variance)));
        const float lumMean = max(0.05f, dot(luma, estimator.shortTermMean));
        const float cv = saturate((lumDev / lumMean - 0.25f) * 0.5f);
        const uint numRaysVariance = uint(cv * float(maxRays) * 0.25f);

        // Give newly spawned surfels extra rays across their first 6 frames instead of dropping straight to 1 on
        // frame 1.
        const uint ageWindow = 6u;
        uint numRaysAge = 0u;
        if (framesAlive < ageWindow)
        {
            const float t = 1.0f - float(framesAlive) / float(ageWindow);
            numRaysAge = uint(t * t * float(maxRays));
        }

        numRequestedRays = min(maxRays,
            max(max(1u, numRaysAge), numRaysOrientation + numRaysTranslation + numRaysInconsistency + numRaysVariance));
    }

    surfel_data updated;
    updated.positionWS = positionWS;
    updated.radius = radius;
    updated.normalWS = normalWS;
    updated.requestedRays = numRequestedRays;
    b_SurfelsData[surfelId] = updated;

    const float3 coordsMin = positionWS - radius * SURFEL_SHARING_SCALE;
    const float3 coordsMax = positionWS + radius * SURFEL_SHARING_SCALE;
    const int3 cellMin = max(surfel_grid_find_cell(gridHeader, coordsMin), int3(0));
    const int3 cellMax = min(surfel_grid_find_cell(gridHeader, coordsMax), gridHeader.cellsCount - int3(1));
    uint multiplicity = 0u;

    for (int x = cellMin.x; x <= cellMax.x; ++x)
    {
        for (int y = cellMin.y; y <= cellMax.y; ++y)
        {
            for (int z = cellMin.z; z <= cellMax.z; ++z)
            {
                commit_to_grid<MetricsEnabled>(gridHeader, int3(x, y, z));
                ++multiplicity;
            }
        }
    }

    if (MetricsEnabled)
    {
        InterlockedAdd(b_SurfelsMetrics[0].surfelsAlive, 1u);
        if (multiplicity > SURFEL_EXPECTED_MULTIPLICITY)
        {
            InterlockedAdd(b_SurfelsMetrics[0].surfelsMultiplicityFailures, 1u);
        }
    }
}

[shader("compute")]
[numthreads(oblo.subgroup_size, 1, 1)]
void main(uint3 dispatchThreadId: SV_DispatchThreadID)
{
    update_dispatch<false>(dispatchThreadId);
}

[shader("compute")]
[numthreads(oblo.subgroup_size, 1, 1)]
void main_metrics(uint3 dispatchThreadId: SV_DispatchThreadID)
{
    update_dispatch<true>(dispatchThreadId);
}
