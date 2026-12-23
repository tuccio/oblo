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
import surfels.contribution;
import surfels.surfel_data;
import tone_mapping.tonemap;
import visibility.visibility_buffer;
import visibility.visibility_utils;

[[vk::binding(0, 0), vk::image_format("rgba8")]]
RWTexture2D<float4> t_InImage;
[[vk::binding(1, 0)]]
StructuredBuffer<surfel_tile_data> b_InTileCoverage;
[[vk::binding(11, 0), vk::image_format("rg32ui")]]
RWTexture2D<uint2> t_InVisibilityBuffer;
[[vk::binding(12, 0), vk::image_format("rgba8")]]
RWTexture2D<float4> t_OutShadedImage;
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
[[vk::binding(SURFEL_LIGHTING_DATA_IN_BINDING, 0)]]
StructuredBuffer<surfel_lighting_data> b_InSurfelsLighting;
[[vk::binding(SURFEL_SPAWN_DATA_BINDING, 0)]]
StructuredBuffer<surfel_spawn_data> b_SurfelsSpawnData;
[[vk::binding(SURFEL_LIGHT_ESTIMATOR_DATA_BINDING, 0)]]
StructuredBuffer<surfel_light_estimator_data> b_SurfelsLightEstimator;

struct push_constants
{
    uint tileSize;
};

[[vk::push_constant]]
push_constants c_PushConstants;

enum surfel_debug_mode : uint
{
    grid_id,
    lighting,
    raycount,
    inconsistency,
    lifetime,
    tile_coverage,
};

void surfel_debug_dispatch<let Mode : surfel_debug_mode>(uint3 groupId, uint groupIndex)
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

    if (Mode == surfel_debug_mode.tile_coverage)
    {
        const uint2 gridPos = screenPos / c_PushConstants.tileSize;
        const uint tileIndex = gridPos.y * round_up_div(resolution.x, c_PushConstants.tileSize) + gridPos.x;
        const surfel_tile_data tile = b_InTileCoverage[tileIndex];
        const float coverage = ecs_entity_is_valid(tile.spawnData.entity) ? tile.worstPixelCoverage : 0.0f;
        t_OutShadedImage[screenPos] = float4(debug_color_map_jet(coverage), 1.0f);
        return;
    }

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

    if (!visibility_calculate_position_and_barycentric_coords(screenPos,
            resolution,
            b_CameraBuffer,
            triangleWS,
            positionWS,
            bc,
            bcDDX,
            bcDDY))
    {
        t_OutShadedImage[screenPos] = t_InImage[screenPos];
        return;
    }

    const surfel_grid_header gridHeader = b_SurfelsGridHeader[0];
    uint minSurfelId = gridHeader.maxSurfels;
    const int3 cell = surfel_grid_find_cell(gridHeader, positionWS);
    uint cellIndex;

    if (surfel_find_grid_entry(b_SurfelsGridHashMap, gridHeader, cell, cellIndex))
    {
        const surfel_grid_cell gridCell = b_SurfelsGrid[cellIndex];

        for (surfel_grid_cell_iterator it = surfel_grid_cell_iterator_begin(gridCell);
            surfel_grid_cell_iterator_has_next(it);
            surfel_grid_cell_iterator_advance(it))
        {
            const uint surfelId = b_SurfelsGridData[it.index];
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

            if (Mode == surfel_debug_mode.grid_id)
            {
                t_OutShadedImage[screenPos] = float4(debug_color_map(surfelId), 1.0f);
                return;
            }
            else if (Mode == surfel_debug_mode.lighting)
            {
                t_OutShadedImage[screenPos] =
                    float4(tonemap_aces_approx(b_InSurfelsLighting[surfelId].irradiance), 1.0f);
                return;
            }
            else if (Mode == surfel_debug_mode.raycount)
            {
                const float maxRays = float(SURFEL_MAX_RAYS_PER_SURFEL);
                t_OutShadedImage[screenPos] =
                    float4(debug_color_map_jet(float(b_SurfelsData[surfelId].requestedRays) / maxRays), 1.0f);
                return;
            }
            else if (Mode == surfel_debug_mode.inconsistency)
            {
                t_OutShadedImage[screenPos] =
                    float4(debug_color_map_jet(b_SurfelsLightEstimator[surfelId].inconsistency), 1.0f);
                return;
            }
            else if (Mode == surfel_debug_mode.lifetime)
            {
                const float spawned = float(b_SurfelsSpawnData[surfelId].spawnTimestamp);
                const float current = float(gridHeader.currentTimestamp);
                t_OutShadedImage[screenPos] =
                    float4(debug_color_map_jet(saturate((current - spawned) / 2048.0f)), 1.0f);
                return;
            }
        }
    }

    if (Mode == surfel_debug_mode.raycount)
    {
        t_OutShadedImage[screenPos] = float4(0.0f, 0.0f, 0.0f, 1.0f);
    }
    else
    {
        t_OutShadedImage[screenPos] = t_InImage[screenPos];
    }
}

[shader("compute")]
[numthreads(8, 8, 1)]
void mode_grid_id(uint3 g: SV_GroupID, uint i: SV_GroupIndex)
{
    surfel_debug_dispatch<surfel_debug_mode.grid_id>(g, i);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void mode_lighting(uint3 g: SV_GroupID, uint i: SV_GroupIndex)
{
    surfel_debug_dispatch<surfel_debug_mode.lighting>(g, i);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void mode_raycount(uint3 g: SV_GroupID, uint i: SV_GroupIndex)
{
    surfel_debug_dispatch<surfel_debug_mode.raycount>(g, i);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void mode_inconsistency(uint3 g: SV_GroupID, uint i: SV_GroupIndex)
{
    surfel_debug_dispatch<surfel_debug_mode.inconsistency>(g, i);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void mode_lifetime(uint3 g: SV_GroupID, uint i: SV_GroupIndex)
{
    surfel_debug_dispatch<surfel_debug_mode.lifetime>(g, i);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void mode_tile_coverage(uint3 g: SV_GroupID, uint i: SV_GroupIndex)
{
    surfel_debug_dispatch<surfel_debug_mode.tile_coverage>(g, i);
}
