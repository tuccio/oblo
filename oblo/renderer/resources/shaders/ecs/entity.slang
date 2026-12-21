module entity;

import oblo_gen;
import renderer.instances;

public struct ecs_entity
{
    public uint id;
};

public static const instance_slot<ecs_entity> EntityIds = { oblo.gen.i_EntityIdBuffer };

public bool ecs_entity_is_valid(ecs_entity e)
{
    return e.id != 0u;
}

public ecs_entity ecs_entity_invalid()
{
    ecs_entity e;
    e.id = 0u;
    return e;
}
