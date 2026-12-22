module instances;

public static const uint OBLO_INSTANCE_DATA_MAX = 32u;

public struct instance_table
{
    public uint64_t bufferAddress[OBLO_INSTANCE_DATA_MAX];
};

[[vk::binding(36, 0)]]
public StructuredBuffer<instance_table> b_InstanceTables;

public uint64_t get_instance_data_address(uint tableId, uint instanceDataId)
{
    return b_InstanceTables[tableId].bufferAddress[instanceDataId];
}

public bool has_instance_data(uint tableId, uint instanceDataId)
{
    return get_instance_data_address(tableId, instanceDataId) != 0u;
}

public struct instance_slot<T>
{
    public uint id;
};

public T* get_instance_data_ptr<T>(uint tableId, uint instanceDataId, uint index)
{
    const uint64_t address = get_instance_data_address(tableId, instanceDataId);
    return ((T*) address) + index;
}

public T* get_instance_data_ptr<T>(uint tableId, instance_slot<T> slot, uint index)
{
    return get_instance_data_ptr<T>(tableId, slot.id, index);
}

public T get_instance_data<T>(uint tableId, uint instanceDataId, uint index)
{
    const uint64_t address = get_instance_data_address(tableId, instanceDataId);
    return ((T*) address)[index];
}

public T get_instance_data<T>(uint tableId, instance_slot<T> slot, uint index)
{
    return get_instance_data<T>(tableId, slot.id, index);
}

public bool has_instance_data<T>(uint tableId, instance_slot<T> slot)
{
    return has_instance_data(tableId, slot.id);
}
