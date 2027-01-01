import ecs.entity;
import renderer.camera;
import renderer.config;
import renderer.geometry.barycentric;
import renderer.geometry.ray;
import renderer.instances;
import renderer.meshes.mesh_attributes;
import renderer.meshes.mesh_handle;
import renderer.meshes.mesh_indices;
import renderer.meshes.mesh_table;
import renderer.random.random;
import renderer.transform;
import renderer.utility.compute_utility;
import renderer.utility.hash_map;
import surfels.reduction;
import surfels.surfel_data;
import visibility.visibility_buffer;
import visibility.visibility_utils;

struct push_constants
{
    uint randomSeed;
};

[[vk::push_constant]]
push_constants c_PushConstants;

[[vk::binding(0, 0)]]
RWStructuredBuffer<surfel_tile_data> b_OutTileCoverage;
[[vk::binding(10, 0), vk::image_format("rg32ui")]]
RWTexture2D<uint2> t_InVisibilityBuffer;
[[vk::binding(16, 0)]]
ConstantBuffer<camera_buffer> b_CameraBuffer;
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

static const uint TILE_STRIDE = 2u;
static const uint THREADS_PER_AXIS = TILE_SIZE / TILE_STRIDE;
static const uint INVALID_SCREEN_POS = 0xffffffffu;

struct tile_candidate
{
    float worstPixelCoverage;
    uint packedScreenPos;
};

groupshared tile_candidate g_GroupCandidates[oblo.subgroup_size];

bool read_geometry(uint2 screenPos, uint2 resolution, out float3 positionWS, out float3 normalWS)
{
    positionWS = float3(0.0f);
    normalWS = float3(0.0f);

    const uint2 visBufferData = t_InVisibilityBuffer[screenPos];
    visibility_buffer_data vb;

    if (!visibility_buffer_parse(visBufferData, vb))
    {
        return false;
    }

    const mesh_handle mesh = get_instance_data(vb.instanceTableId, MeshHandles, vb.instanceId);
    transform* xform = get_instance_data_ptr(vb.instanceTableId, TransformBuffer, vb.instanceId);
    const mesh_table meshTable = mesh_table_fetch(mesh);
    const uint3 vertexIndices = mesh_get_meshlet_indices(meshTable, mesh, vb.meshletId, vb.meshletTriangleId);

    geo_triangle triangleWS;
    float3 triangleNormal[3];

    [unroll]
    for (uint i = 0u; i < 3u; ++i)
    {
        const uint vertexId = vertexIndices[i];
        triangleWS.v[i] = mul(xform->localToWorld, float4(mesh_get_position(meshTable, vertexId), 1.0f)).xyz;
        triangleNormal[i] = mesh_get_normal(meshTable, vertexId);
    }

    const float2 ndc = screen_to_ndc(screenPos, resolution);
    const ray cameraRay = visibility_calculate_camera_ray(b_CameraBuffer, ndc);

    float intersectionDistance;
    if (!distance_from_triangle_plane(cameraRay, triangleWS, intersectionDistance))
    {
        return false;
    }

    positionWS = ray_point_at(cameraRay, intersectionDistance);
    barycentric_coords bc;
    barycentric_calculate(bc, triangleWS.v, positionWS);

    const float3 N = barycentric_interpolate(bc, triangleNormal);
    normalWS = normalize(mul((float3x3) xform->normalMatrix, N));

    return all(bc.lambda >= float3(0.0f));
}

bool read_spawn_data(uint2 screenPos, uint2 resolution, out surfel_spawn_data spawnData)
{
    spawnData = surfel_spawn_data_invalid();

    const uint2 visBufferData = t_InVisibilityBuffer[screenPos];
    visibility_buffer_data vb;

    if (!visibility_buffer_parse(visBufferData, vb))
    {
        return false;
    }

    const mesh_handle mesh = get_instance_data(vb.instanceTableId, MeshHandles, vb.instanceId);
    transform* xform = get_instance_data_ptr(vb.instanceTableId, TransformBuffer, vb.instanceId);
    const mesh_table meshTable = mesh_table_fetch(mesh);
    const uint3 vertexIndices = mesh_get_meshlet_indices(meshTable, mesh, vb.meshletId, vb.meshletTriangleId);

    geo_triangle triangleWS;

    [unroll]
    for (uint i = 0u; i < 3u; ++i)
    {
        const uint vertexId = vertexIndices[i];
        triangleWS.v[i] = mul(xform->localToWorld, float4(mesh_get_position(meshTable, vertexId), 1.0f)).xyz;
    }

    const float2 ndc = screen_to_ndc(screenPos, resolution);
    const ray cameraRay = visibility_calculate_camera_ray(b_CameraBuffer, ndc);

    float intersectionDistance;
    if (!distance_from_triangle_plane(cameraRay, triangleWS, intersectionDistance))
    {
        return false;
    }

    const float3 positionWS = ray_point_at(cameraRay, intersectionDistance);
    barycentric_coords bc;
    barycentric_calculate(bc, triangleWS.v, positionWS);

    spawnData.entity = get_instance_data(vb.instanceTableId, EntityIds, vb.instanceId);
    spawnData.packedMeshletAndTriangleId = visBufferData.y - 1u;
    spawnData.barycentricU = bc.lambda.x;
    spawnData.barycentricV = bc.lambda.y;
    spawnData.spawnTimestamp = 0u;

    return all(bc.lambda >= float3(0.0f));
}

float calculate_weight_contribution(float3 position, float3 normal)
{
    float weightSum = 0.0f;
    const surfel_grid_header header = b_SurfelsGridHeader[0];
    const int3 cell = surfel_grid_find_cell(header, position);

    if (surfel_grid_has_cell(header, cell))
    {
        uint cellIndex;

        if (!surfel_find_grid_entry(b_SurfelsGridHashMap, header, cell, cellIndex))
        {
            return weightSum;
        }

        const surfel_grid_cell gridCell = b_SurfelsGrid[cellIndex];

        for (surfel_grid_cell_iterator it = surfel_grid_cell_iterator_begin(gridCell);
            surfel_grid_cell_iterator_has_next(it);
            surfel_grid_cell_iterator_advance(it))
        {
            const uint surfelId = b_SurfelsGridData[it.index];
            const surfel_data surfel = b_SurfelsData[surfelId];
            const float3 pToS = surfel.positionWS - position;
            const float distance2 = dot(pToS, pToS);
            const float threshold = SURFEL_SHARING_SPAWN_SCALE * surfel.radius * surfel.radius;

            if (distance2 <= threshold)
            {
                const float cosAngle = dot(surfel.normalWS, normal);

                // This has to stay consistent with overcoverage to avoid killing surfels we just spawned
                if (cosAngle >= SURFEL_COVERAGE_MIN_COS_ANGLE &&
                    distance2 * SURFEL_COVERAGE_DISTANCE2_SCALE < threshold)
                {
                    return 1.0f;
                }

                if (cosAngle > 0.0f)
                {
                    const float distanceWeight = max(1.0f - (distance2 / threshold), 0.0f);
                    const float planeDistance = abs(dot(pToS, normal));
                    const float planeWeight = saturate(1.0f - planeDistance / max(1e-4f, surfel.radius * 0.5f));
                    weightSum += cosAngle * distanceWeight * planeWeight;

                    if (weightSum >= 1.0f)
                    {
                        return weightSum;
                    }
                }
            }
        }
    }

    return weightSum;
}

[shader("compute")]
[numthreads(THREADS_PER_AXIS, THREADS_PER_AXIS, 1)]
void main(uint3 groupThreadId: SV_GroupThreadID, uint3 groupId: SV_GroupID, uint localIndex: SV_GroupIndex)
{
    uint2 resolution;
    t_InVisibilityBuffer.GetDimensions(resolution.x, resolution.y);

    uint workgroupSeed = random_seed(c_PushConstants.randomSeed, groupId.y * uint(TILE_SIZE) + groupId.x);
    const uint jitter = hash_pcg(workgroupSeed) % (TILE_STRIDE * TILE_STRIDE);
    const uint2 jitterOffset = uint2(jitter % TILE_STRIDE, jitter / TILE_STRIDE);

    const uint2 screenPos = groupId.xy * uint(TILE_SIZE) + groupThreadId.xy * TILE_STRIDE + jitterOffset;
    const bool withinScreenBounds = screenPos.x < resolution.x && screenPos.y < resolution.y;

    float3 positionWS;
    float3 normalWS;

    const bool hasGeometry = withinScreenBounds && read_geometry(screenPos, resolution, positionWS, normalWS);
    const float weightSum = hasGeometry ? calculate_weight_contribution(positionWS, normalWS) : NO_SURFELS_NEEDED;

    const uint subgroupId = localIndex / WaveGetLaneCount();
    const uint lane = WaveGetLaneIndex();

    if (localIndex < oblo.subgroup_size)
    {
        tile_candidate empty;
        empty.worstPixelCoverage = NO_SURFELS_NEEDED;
        empty.packedScreenPos = INVALID_SCREEN_POS;
        g_GroupCandidates[localIndex] = empty;
    }

    GroupMemoryBarrierWithGroupSync();

    uint subgroupSeed = random_seed(workgroupSeed, subgroupId);

    {
        const uint bestCandidateIdx = find_lowest_within_subgroup_rand(weightSum, subgroupSeed);
        const uint subgroupOutIndex = (hash_pcg(workgroupSeed) + subgroupId) % oblo.subgroup_size;

        if (bestCandidateIdx == lane)
        {
            tile_candidate candidate;
            candidate.worstPixelCoverage = weightSum;
            candidate.packedScreenPos =
                hasGeometry ? ((screenPos.y << 16u) | (screenPos.x & 0xffffu)) : INVALID_SCREEN_POS;
            g_GroupCandidates[subgroupOutIndex] = candidate;
        }
    }

    GroupMemoryBarrierWithGroupSync();

    if (subgroupId == 0u)
    {
        const tile_candidate candidate = g_GroupCandidates[lane];
        const uint bestCandidateIdx = find_lowest_within_subgroup(candidate.worstPixelCoverage);
        const tile_candidate best = g_GroupCandidates[bestCandidateIdx];

        if (WaveIsFirstLane())
        {
            surfel_tile_data result;
            result.worstPixelCoverage = best.worstPixelCoverage;
            result.spawnData = surfel_spawn_data_invalid();

            if (best.packedScreenPos != INVALID_SCREEN_POS && best.worstPixelCoverage < NO_SURFELS_NEEDED)
            {
                const uint2 winnerPos = uint2(best.packedScreenPos & 0xffffu, best.packedScreenPos >> 16u);
                surfel_spawn_data spawnData;
                if (read_spawn_data(winnerPos, resolution, spawnData))
                {
                    result.spawnData = spawnData;
                }
            }

            const uint3 numWorkGroups = get_num_workgroups();
            const uint globalIndex = groupId.y * numWorkGroups.x + groupId.x;
            b_OutTileCoverage[globalIndex] = result;
        }
    }
}
