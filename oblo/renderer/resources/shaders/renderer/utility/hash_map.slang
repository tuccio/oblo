module hash_map;

import renderer.random.random;

public static const uint HASH_MAP_EMPTY_ID = 0u;

public struct hash_map_entry
{
    public uint state;
    public uint id;
};

public uint hash_map_calculate(uint id)
{
    const uint seed = 0xC0FFEE42u;
    const uint h = hash_tea(id, seed);
    return h == HASH_MAP_EMPTY_ID ? 1u : h;
}

public uint hash_map_index_probe(uint h, uint i, uint tableMask)
{
    return (h + i) & tableMask;
}

public bool hash_map_try_find(hash_map_entry e, uint id, out bool entryUsed)
{
    const bool inUse = e.id != HASH_MAP_EMPTY_ID;
    entryUsed = inUse;
    return inUse && e.id == id;
}
