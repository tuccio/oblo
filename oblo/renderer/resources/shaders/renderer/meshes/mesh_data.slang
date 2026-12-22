module mesh_data;

import renderer.geometry.volumes;
import renderer.meshes.mesh_defines;
import renderer.meshes.mesh_table;

public struct mesh_draw_range
{
    public uint vertexOffset;
    public uint indexOffset;
    public uint meshletOffset;
    public uint meshletCount;
};

public struct meshlet_draw_range
{
    public uint vertexOffset;
    public uint vertexCount;
    public uint indexOffset;
    public uint indexCount;
};

public struct full_index_buffer
{
    public uint64_t deviceAddress;
    public uint indexType;
    public uint _padding;
};

public aabb mesh_get_aabb(mesh_table t, uint meshId)
{
    const uint64_t address = t.meshDataAddress + t.meshDataOffsets[uint(mesh_data_slot.aabbs)];
    const padded_aabb padded = ((padded_aabb*)address)[meshId];

    aabb res;
    res.min = padded.min;
    res.max = padded.max;
    return res;
}

public full_index_buffer mesh_get_full_index_buffer(mesh_table t, uint meshId)
{
    const uint64_t address = t.meshDataAddress + t.meshDataOffsets[uint(mesh_data_slot.full_index_buffer)];
    return ((full_index_buffer*)address)[meshId];
}

public mesh_draw_range mesh_get_draw_range(mesh_table t, uint meshId)
{
    const uint64_t address = t.meshDataAddress + t.meshDataOffsets[uint(mesh_data_slot.draw_range)];
    return ((mesh_draw_range*)address)[meshId];
}

public meshlet_draw_range mesh_get_meshlet_draw_range(mesh_table t, uint meshletId)
{
    return ((meshlet_draw_range*)t.meshletDataAddress)[meshletId];
}
