import ecs.entity;
import renderer.camera;
import renderer.debug.colors;
import renderer.geometry.barycentric;
import renderer.geometry.ray;
import renderer.instances;
import renderer.material;
import renderer.math;
import renderer.meshes.mesh_attributes;
import renderer.meshes.mesh_handle;
import renderer.meshes.mesh_indices;
import renderer.meshes.mesh_table;
import renderer.quad;
import renderer.transform;
import renderer.utility.hash_map;
import surfels.surfel_data;
import tone_mapping.tonemap;
import visibility.visibility_buffer;
import visibility.visibility_utils;

[[vk::binding(0, 0)]] [[vk::image_format("rgba8")]] RWTexture2D<float4> t_InImage;
[[vk::binding(11, 0)]] [[vk::image_format("rg32ui")]] RWTexture2D<uint2> t_InVisibilityBuffer;
[[vk::binding(12, 0)]] [[vk::image_format("rgba8")]] RWTexture2D<float4> t_OutShadedImage;
[[vk::binding(16, 0)]] ConstantBuffer<camera_buffer> b_CameraBuffer;

#ifdef MODE_SURFEL_TILE_COVERAGE
[[vk::binding(1, 0)]] StructuredBuffer<surfel_tile_data> b_InTileCoverage;

struct push_constants
{
    uint tileSize;
};

[[vk::push_constant]] push_constants c_PushConstants;
#else
[[vk::binding(SURFEL_DATA_BINDING, 0)]] StructuredBuffer<surfel_data> b_SurfelsData;
[[vk::binding(SURFEL_GRID_BINDING, 0)]] ByteAddressBuffer b_SurfelsGrid;
[[vk::binding(SURFEL_GRID_HASH_BINDING, 0)]] ByteAddressBuffer b_SurfelsGridHashMap;
[[vk::binding(SURFEL_GRID_DATA_BINDING, 0)]] ByteAddressBuffer b_SurfelsGridData;
[[vk::binding(SURFEL_LIGHTING_DATA_IN_BINDING, 0)]] StructuredBuffer<surfel_lighting_data> b_InSurfelsLighting;
[[vk::binding(SURFEL_SPAWN_DATA_BINDING, 0)]] StructuredBuffer<surfel_spawn_data> b_SurfelsSpawnData;

#ifdef MODE_SURFEL_INCONSISTENCY
[[vk::binding(SURFEL_LIGHT_ESTIMATOR_DATA_BINDING, 0)]] StructuredBuffer<surfel_light_estimator_data> b_SurfelsLightEstimator;
#endif

bool find_grid_entry(surfel_grid_header header, uint hashMask, int3 cell, out uint outIndex)
{
    const uint hash = surfel_grid_cell_hash(header, cell);

    for (uint i = 0u; i < SURFEL_HASH_MAX_PROBES; ++i)
    {
        const uint cellIndex = hash_map_index_probe(hash, i, hashMask);
        const hash_map_entry entry = b_SurfelsGridHashMap.Load<hash_map_entry>(surfel_hash_entry_offset(cellIndex));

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
#endif

[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 groupId : SV_GroupID, uint groupIndex : SV_GroupIndex)
{
    const uint2 localGroupId = quad_remap_lane_8x8(groupIndex);
    const uint2 screenPos = groupId.xy * 8u + localGroupId;

    uint2 resolution;
    t_InVisibilityBuffer.GetDimensions(resolution.x, resolution.y);

    if (screenPos.x >= resolution.x || screenPos.y >= resolution.y)
    {
        return;
    }

    const uint2 visBufferData = t_InVisibilityBuffer[screenPos];
    visibility_buffer_data vb;

    if (!visibility_buffer_parse(visBufferData, vb))
    {
        t_OutShadedImage[screenPos] = t_InImage[screenPos];
        return;
    }

#ifdef MODE_SURFEL_TILE_COVERAGE
    const uint2 gridPos = screenPos / c_PushConstants.tileSize;
    const uint tileIndex = gridPos.y * round_up_div(resolution.x, c_PushConstants.tileSize) + gridPos.x;
    const surfel_tile_data tile = b_InTileCoverage[tileIndex];
    const float coverage = ecs_entity_is_valid(tile.spawnData.entity) ? tile.worstPixelCoverage : 0.0f;
    t_OutShadedImage[screenPos] = float4(debug_color_map_jet(coverage), 1.0f);
#else
    const mesh_handle mesh = get_instance_data(vb.instanceTableId, MeshHandles, vb.instanceId);
    const transform xform = get_instance_data(vb.instanceTableId, TransformBuffer, vb.instanceId);
    const mesh_table meshTable = mesh_table_fetch(mesh);
    const uint3 vertexIndices = mesh_get_meshlet_indices(meshTable, mesh, vb.meshletId, vb.meshletTriangleId);

    geo_triangle triangleWS;

    [unroll]
    for (uint i = 0u; i < 3u; ++i)
    {
        triangleWS.v[i] = mul(xform.localToWorld, float4(mesh_get_position(meshTable, vertexIndices[i]), 1.0f)).xyz;
    }

    barycentric_coords bc;
    barycentric_coords bcDDX;
    barycentric_coords bcDDY;
    float3 positionWS;

    if (!visibility_calculate_position_and_barycentric_coords(
            screenPos, resolution, b_CameraBuffer, triangleWS, positionWS, bc, bcDDX, bcDDY))
    {
        t_OutShadedImage[screenPos] = t_InImage[screenPos];
        return;
    }

    const surfel_grid_header gridHeader = b_SurfelsGrid.Load<surfel_grid_header>(0u);
    const uint hashMask = b_SurfelsGridHashMap.Load<uint>(0u);
    uint minSurfelId = gridHeader.maxSurfels;
    const int3 cell = surfel_grid_find_cell(gridHeader, positionWS);
    uint cellIndex;

    if (find_grid_entry(gridHeader, hashMask, cell, cellIndex))
    {
        const surfel_grid_cell gridCell = b_SurfelsGrid.Load<surfel_grid_cell>(surfel_grid_cell_offset(cellIndex));

        for (surfel_grid_cell_iterator it = surfel_grid_cell_iterator_begin(gridCell);
             surfel_grid_cell_iterator_has_next(it);
             surfel_grid_cell_iterator_advance(it))
        {
            const uint surfelId = b_SurfelsGridData.Load<uint>(surfel_grid_data_offset(it.index));
            const surfel_data surfel = b_SurfelsData[surfelId];
            const float3 pToS = surfel.positionWS - positionWS;

            if (dot(pToS, pToS) <= surfel.radius * surfel.radius)
            {
                minSurfelId = min(minSurfelId, surfelId);
            }
        }

        if (minSurfelId < gridHeader.maxSurfels)
        {
            const uint surfelId = minSurfelId;
    #if defined(MODE_SURFEL_GRID_ID)
            t_OutShadedImage[screenPos] = float4(debug_color_map(surfelId), 1.0f);
            return;
    #elif defined(MODE_SURFEL_LIGHTING)
            t_OutShadedImage[screenPos] = float4(tonemap_aces_approx(b_InSurfelsLighting[surfelId].irradiance), 1.0f);
            return;
    #elif defined(MODE_SURFEL_RAYCOUNT)
            const float maxRays = float(SURFEL_MAX_RAYS_PER_SURFEL);
            t_OutShadedImage[screenPos] = float4(debug_color_map_jet(float(b_SurfelsData[surfelId].requestedRays) / maxRays), 1.0f);
            return;
    #elif defined(MODE_SURFEL_INCONSISTENCY)
            t_OutShadedImage[screenPos] = float4(debug_color_map_jet(b_SurfelsLightEstimator[surfelId].inconsistency), 1.0f);
            return;
    #elif defined(MODE_SURFEL_LIFETIME)
            const float spawned = float(b_SurfelsSpawnData[surfelId].spawnTimestamp);
            const float current = float(gridHeader.currentTimestamp);
            t_OutShadedImage[screenPos] = float4(debug_color_map_jet(saturate((current - spawned) / 2048.0f)), 1.0f);
            return;
    #endif
        }
    }

    #if defined(MODE_SURFEL_RAYCOUNT)
    t_OutShadedImage[screenPos] = float4(0.0f, 0.0f, 0.0f, 1.0f);
    #else
    t_OutShadedImage[screenPos] = t_InImage[screenPos];
    #endif
#endif
}
