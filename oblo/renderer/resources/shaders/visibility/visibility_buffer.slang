module visibility_buffer;

import renderer.instance_id;

public static const uint OBLO_VISIBILITY_BUFFER_SHIFT_MESHLET_ID = 8u;
public static const uint OBLO_VISIBILITY_BUFFER_MASK_TRIANGLE_ID = 255u;

public struct visibility_buffer_data
{
    public uint instanceTableId;
    public uint instanceId;
    public uint meshletId;
    public uint meshletTriangleId;
};

public void visibility_buffer_parse_instance_ids(uint packedX, inout visibility_buffer_data r)
{
    instance_parse_global_id(packedX, r.instanceTableId, r.instanceId);
}

public void visibility_buffer_parse_meshlet_ids(uint packedY, inout visibility_buffer_data r)
{
    r.meshletTriangleId = packedY & OBLO_VISIBILITY_BUFFER_MASK_TRIANGLE_ID;
    r.meshletId = packedY >> OBLO_VISIBILITY_BUFFER_SHIFT_MESHLET_ID;
}

public uint2 visibility_buffer_pack(visibility_buffer_data data)
{
    uint2 r;
    r.x = instance_pack_global_id(data.instanceTableId, data.instanceId);
    r.y = (data.meshletTriangleId & OBLO_VISIBILITY_BUFFER_MASK_TRIANGLE_ID) |
        (data.meshletId << OBLO_VISIBILITY_BUFFER_SHIFT_MESHLET_ID);
    r.y += 1u;
    return r;
}

public bool visibility_buffer_parse(uint2 visBuffer, out visibility_buffer_data r)
{
    const bool valid = visBuffer.y != 0u;
    visibility_buffer_parse_instance_ids(visBuffer.x, r);
    visibility_buffer_parse_meshlet_ids(visBuffer.y - 1u, r);
    return valid;
}
