module mesh_indices;

import renderer.meshes.mesh_data;
import renderer.meshes.mesh_handle;
import renderer.meshes.mesh_table;

public uint8_t mesh_get_index_u8(mesh_table t, uint indexId)
{
    return ((uint8_t*)t.indexDataAddress)[indexId];
}

public uint3 meshlet_get_triangle_microindices(
    mesh_table t, mesh_draw_range meshRange, meshlet_draw_range meshletRange, uint meshletTriangleId)
{
    const uint localIndexOffset = meshletTriangleId * 3u;
    const uint globalIndexOffset = meshRange.indexOffset + meshletRange.indexOffset + localIndexOffset;

    return uint3(
        uint(mesh_get_index_u8(t, globalIndexOffset)),
        uint(mesh_get_index_u8(t, globalIndexOffset + 1u)),
        uint(mesh_get_index_u8(t, globalIndexOffset + 2u)));
}

public uint3 mesh_get_meshlet_indices(mesh_table t, mesh_handle mesh, uint meshletId, uint meshletTriangleId)
{
    const uint meshIndex = mesh_handle_as_index(mesh);
    const mesh_draw_range meshRange = mesh_get_draw_range(t, meshIndex);
    const meshlet_draw_range meshletRange = mesh_get_meshlet_draw_range(t, meshletId);

    return uint3(meshRange.vertexOffset + meshletRange.vertexOffset) +
        meshlet_get_triangle_microindices(t, meshRange, meshletRange, meshletTriangleId);
}
