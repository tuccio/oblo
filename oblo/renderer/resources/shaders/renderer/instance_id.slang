module instance_id;

public static const uint OBLO_INSTANCE_GLOBAL_ID_BITS = 24u;
public static const uint OBLO_INSTANCE_TABLE_ID_BITS = 4u;
public static const uint OBLO_INSTANCE_ID_BITS = 20u;
public static const uint OBLO_INSTANCE_ID_MASK = 0xFFFFFu;

public void instance_parse_global_id(uint globalInstanceId, out uint instanceTableId, out uint instanceId)
{
    instanceTableId = globalInstanceId >> OBLO_INSTANCE_ID_BITS;
    instanceId = globalInstanceId & OBLO_INSTANCE_ID_MASK;
}

public uint instance_pack_global_id(uint instanceTableId, uint instanceId)
{
    return (instanceTableId << OBLO_INSTANCE_ID_BITS) | instanceId;
}
