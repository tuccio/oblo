module entity_set;

import ecs.entity;

public static const uint g_EcsEntityGenBits = 4u;
public static const uint g_EcsEntityIndexBits = 32u - g_EcsEntityGenBits;
public static const uint g_EcsEntityGenMask = ~0u << g_EcsEntityIndexBits;
public static const uint g_EcsEntityIndexMask = ~g_EcsEntityGenMask;

public struct ecs_entity_set_entry
{
    public ecs_entity entity;
    public uint globalInstanceId;
};

[[vk::binding(20, 0)]]
public StructuredBuffer<ecs_entity_set_entry> b_EcsEntitySet;

public bool ecs_entity_set_try_find(ecs_entity e, out ecs_entity_set_entry entry)
{
    const uint index = e.id & g_EcsEntityIndexMask;

    // Total number of entries is stored in element 0 (invalid entity 0 slot)
    const uint numEntries = b_EcsEntitySet[0].entity.id;

    if (index >= numEntries)
    {
        entry = {};
        return false;
    }

    entry = b_EcsEntitySet[index];
    return ecs_entity_is_valid(e) && entry.entity.id == e.id;
}
