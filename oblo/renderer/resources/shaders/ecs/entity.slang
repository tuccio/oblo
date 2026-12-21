module entity;

public struct ecs_entity
{
    public uint id;
};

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
