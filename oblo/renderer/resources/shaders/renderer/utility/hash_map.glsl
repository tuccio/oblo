#ifndef OBLO_INCLUDE_RENDERER_SPATIAL_HASH
#define OBLO_INCLUDE_RENDERER_SPATIAL_HASH

#include <renderer/random/random>

const uint HASH_MAP_EMPTY_ID = 0;

struct hash_map_entry
{
    uint state;
    uint id;
};

uint hash_map_calculate(in uint id)
{
    const uint seed = 0xC0FFEE42u;
    const uint h = hash_tea(id, seed);
    return h == HASH_MAP_EMPTY_ID ? 1u : h;
}

uint hash_map_index_probe(in uint h, in uint i, in uint tableMask)
{
    return (h + i) & tableMask;
}

#define HASH_MAP_TRY_ACQUIRE(Entry, Id, Result)                                                                        \
    {                                                                                                                  \
        const uint hashMapEntryPrevId = atomicCompSwap((Entry).id, HASH_MAP_EMPTY_ID, Id);                             \
        Result = (hashMapEntryPrevId == HASH_MAP_EMPTY_ID) || (hashMapEntryPrevId == Id);                              \
    }

bool hash_map_try_find(in hash_map_entry e, in uint id, out bool entryUsed)
{
    // If the entry is used but the id is not the same, we want to keep searching
    const bool inUse = e.id != HASH_MAP_EMPTY_ID;
    entryUsed = inUse;
    return inUse && e.id == id;
}

#endif
