module mesh_indices_rt;

import renderer.meshes.mesh_data;
import renderer.meshes.mesh_defines;
import renderer.meshes.mesh_handle;
import renderer.meshes.mesh_table;

public uint16_t mesh_get_full_index_u16(full_index_buffer fullIndexBuffer, uint indexId)
{
    return ((uint16_t*)fullIndexBuffer.deviceAddress)[indexId];
}

public uint mesh_get_full_index_u32(full_index_buffer fullIndexBuffer, uint indexId)
{
    return ((uint*)fullIndexBuffer.deviceAddress)[indexId];
}

public uint3 mesh_get_primitive_indices(mesh_table t, mesh_handle mesh, uint primitiveId)
{
    const uint meshIndex = mesh_handle_as_index(mesh);
    const mesh_draw_range meshRange = mesh_get_draw_range(t, meshIndex);
    const full_index_buffer fullIndexBuffer = mesh_get_full_index_buffer(t, meshIndex);

    const uint globalIndexOffset = primitiveId * 3u;
    uint3 localIndices;

    if (fullIndexBuffer.indexType == OBLO_MESH_DATA_INDEX_TYPE_U16)
    {
        localIndices = uint3(
            uint(mesh_get_full_index_u16(fullIndexBuffer, globalIndexOffset)),
            uint(mesh_get_full_index_u16(fullIndexBuffer, globalIndexOffset + 1u)),
            uint(mesh_get_full_index_u16(fullIndexBuffer, globalIndexOffset + 2u)));
    }
    else
    {
        localIndices = uint3(
            mesh_get_full_index_u32(fullIndexBuffer, globalIndexOffset),
            mesh_get_full_index_u32(fullIndexBuffer, globalIndexOffset + 1u),
            mesh_get_full_index_u32(fullIndexBuffer, globalIndexOffset + 2u));
    }

    return uint3(meshRange.vertexOffset) + localIndices;
}
