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
import renderer.utility.hash_map;
import surfels.reduction;
import surfels.surfel_data;
import visibility.visibility_buffer;
import visibility.visibility_utils;

struct push_constants
{
    uint randomSeed;
};

[[vk::push_constant]] push_constants c_PushConstants;

[[vk::binding(0, 0)]] RWStructuredBuffer<surfel_tile_data> b_OutTileCoverage;
[[vk::binding(10, 0)]] [[vk::image_format("rg32ui")]] RWTexture2D<uint2> t_InVisibilityBuffer;
[[vk::binding(16, 0)]] ConstantBuffer<camera_buffer> b_CameraBuffer;
[[vk::binding(SURFEL_DATA_BINDING, 0)]] StructuredBuffer<surfel_data> b_SurfelsData;
[[vk::binding(SURFEL_GRID_BINDING, 0)]] StructuredBuffer<uint> b_SurfelsGrid;
[[vk::binding(SURFEL_GRID_HASH_BINDING, 0)]] StructuredBuffer<uint> b_SurfelsGridHashMap;
[[vk::binding(SURFEL_GRID_DATA_BINDING, 0)]] StructuredBuffer<uint> b_SurfelsGridData;

groupshared surfel_tile_data g_GroupCandidates[OBLO_SUBGROUP_SIZE];

uint3 get_num_workgroups()
{
    return spirv_asm
    {
        result:$$uint3 = OpLoad builtin(NumWorkgroups:uint3);
    };
}

bool read_spawn_data(
    uint2 screenPos, uint2 resolution, out surfel_spawn_data spawnData, out float3 positionWS, out float3 normalWS)
{
    spawnData = surfel_spawn_data_invalid();
    positionWS = float3(0.0f);
    normalWS = float3(0.0f);

    const uint2 visBufferData = t_InVisibilityBuffer[screenPos];
    visibility_buffer_data vb;

    if (!visibility_buffer_parse(visBufferData, vb))
    {
        return false;
    }

    const mesh_handle mesh = get_instance_data(vb.instanceTableId, MeshHandles, vb.instanceId);
    const transform xform = get_instance_data(vb.instanceTableId, TransformBuffer, vb.instanceId);
    const mesh_table meshTable = mesh_table_fetch(mesh);
    const uint3 vertexIndices = mesh_get_meshlet_indices(meshTable, mesh, vb.meshletId, vb.meshletTriangleId);

    geo_triangle triangleWS;
    float3 triangleNormal[3];

    [unroll]
    for (uint i = 0u; i < 3u; ++i)
    {
        const uint vertexId = vertexIndices[i];
        triangleWS.v[i] = mul(xform.localToWorld, float4(mesh_get_position(meshTable, vertexId), 1.0f)).xyz;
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
    normalWS = normalize(mul((float3x3)xform.normalMatrix, N));

    spawnData.entity = get_instance_data(vb.instanceTableId, EntityIds, vb.instanceId);
    spawnData.packedMeshletAndTriangleId = visBufferData.y - 1u;
    spawnData.barycentricU = bc.lambda.x;
    spawnData.barycentricV = bc.lambda.y;
    spawnData.spawnTimestamp = 0u;

    return all(bc.lambda >= float3(0.0f));
}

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

float calculate_weight_contribution(float3 position, float3 normal)
{
    float weightSum = 0.0f;
    const surfel_grid_header header = surfel_grid_header_load(b_SurfelsGrid);
    const int3 cell = surfel_grid_find_cell(header, position);

    if (surfel_grid_has_cell(header, cell))
    {
        const uint hashMask = b_SurfelsGridHashMap[0u];
        uint cellIndex;

        if (!find_grid_entry(header, hashMask, cell, cellIndex))
        {
            return weightSum;
        }

        const surfel_grid_cell gridCell = surfel_grid_cell_load(b_SurfelsGrid, cellIndex);

        for (surfel_grid_cell_iterator it = surfel_grid_cell_iterator_begin(gridCell);
             surfel_grid_cell_iterator_has_next(it);
             surfel_grid_cell_iterator_advance(it))
        {
            const uint surfelId = b_SurfelsGridData[surfel_grid_data_word(it.index)];
            const surfel_data surfel = b_SurfelsData[surfelId];
            const float3 pToS = surfel.positionWS - position;
            const float distance2 = dot(pToS, pToS);
            const float threshold = SURFEL_SHARING_SPAWN_SCALE * surfel.radius * surfel.radius;

            if (distance2 <= threshold)
            {
                const float angleWeight = max(dot(surfel.normalWS, normal), 0.0f);
                const float distanceWeight = max(1.0f - (distance2 / threshold) * 4.0f, 1.0f);
                weightSum += angleWeight * distanceWeight;
            }
        }
    }

    return weightSum;
}

[shader("compute")]
[numthreads(TILE_SIZE, TILE_SIZE, 1)]
void main(uint3 dispatchThreadId : SV_DispatchThreadID, uint3 groupId : SV_GroupID, uint localIndex : SV_GroupIndex)
{
    uint2 resolution;
    t_InVisibilityBuffer.GetDimensions(resolution.x, resolution.y);

    const uint2 screenPos = dispatchThreadId.xy;
    const bool withinScreenBounds = screenPos.x < resolution.x && screenPos.y < resolution.y;

    float3 positionWS;
    float3 normalWS;
    surfel_spawn_data spawnData;

    const bool hasGeometry =
        withinScreenBounds && read_spawn_data(screenPos, resolution, spawnData, positionWS, normalWS);

    float weightSum = hasGeometry ? calculate_weight_contribution(positionWS, normalWS) : NO_SURFELS_NEEDED;

    if (!hasGeometry)
    {
        spawnData = surfel_spawn_data_invalid();
    }

    const uint subgroupId = localIndex / WaveGetLaneCount();
    const uint lane = WaveGetLaneIndex();

    if (localIndex < OBLO_SUBGROUP_SIZE)
    {
        surfel_tile_data empty;
        empty.worstPixelCoverage = NO_SURFELS_NEEDED;
        empty.spawnData = surfel_spawn_data_invalid();
        g_GroupCandidates[localIndex] = empty;
    }

    GroupMemoryBarrierWithGroupSync();

    uint workgroupSeed = random_seed(c_PushConstants.randomSeed, groupId.y * uint(TILE_SIZE) + groupId.x);
    uint subgroupSeed = random_seed(workgroupSeed, subgroupId);

    {
        const uint bestCandidateIdx = find_lowest_within_subgroup_rand(weightSum, subgroupSeed);
        const uint subgroupOutIndex = (hash_pcg(workgroupSeed) + subgroupId) % OBLO_SUBGROUP_SIZE;

        if (bestCandidateIdx == lane)
        {
            surfel_tile_data tileData;
            tileData.worstPixelCoverage = weightSum;
            tileData.spawnData = spawnData;
            g_GroupCandidates[subgroupOutIndex] = tileData;
        }
    }

    GroupMemoryBarrierWithGroupSync();

    if (subgroupId == 0u)
    {
        const surfel_tile_data candidate = g_GroupCandidates[lane];
        const uint bestCandidateIdx = find_lowest_within_subgroup(candidate.worstPixelCoverage);
        const surfel_tile_data result = g_GroupCandidates[bestCandidateIdx];

        if (WaveIsFirstLane())
        {
            const uint3 numWorkGroups = get_num_workgroups();
            const uint globalIndex = groupId.y * numWorkGroups.x + groupId.x;
            b_OutTileCoverage[globalIndex] = result;
        }
    }
}
