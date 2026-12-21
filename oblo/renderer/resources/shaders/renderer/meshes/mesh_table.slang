module mesh_table;

import renderer.meshes.mesh_defines;
import renderer.meshes.mesh_handle;

// Must match mesh_database::mesh_table_gpu
public struct mesh_table
{
    public uint64_t vertexDataAddress;
    public uint64_t indexDataAddress;
    public uint64_t meshDataAddress;
    public uint64_t meshletDataAddress;
    public uint attributesMask;
    public uint indexType;
    public uint attributeOffsets[uint(vertex_attribute.count)];
    public uint meshDataOffsets[uint(mesh_data_slot.count)];
};

[[vk::binding(33, 0)]]
public StructuredBuffer<mesh_table> b_MeshTables;

public uint mesh_handle_as_table_index(mesh_handle h)
{
    return h.value >> 24u;
}

public uint mesh_handle_as_index(mesh_handle h)
{
    const uint mask = ~0u >> 8u;
    return (h.value & mask) - 1u;
}

public mesh_table mesh_table_fetch(mesh_handle h)
{
    return b_MeshTables[mesh_handle_as_table_index(h)];
}

public bool mesh_table_has_attributes(mesh_table t, uint meshAttributes)
{
    return (t.attributesMask & meshAttributes) != 0u;
}
