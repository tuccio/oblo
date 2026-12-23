import ecs.entity;
import renderer.config;
import renderer.random.random;
import surfels.surfel_data;

[[vk::binding(0, 0)]]
StructuredBuffer<surfel_tile_data> b_TileCoverage;
[[vk::binding(SURFEL_STACK_BINDING, 0)]]
RWStructuredBuffer<uint> b_SurfelsStack;
[[vk::binding(SURFEL_STACK_COUNTER_BINDING, 0)]]
RWStructuredBuffer<int> b_SurfelsStackCounter;
[[vk::binding(SURFEL_SPAWN_DATA_BINDING, 0)]]
RWStructuredBuffer<surfel_spawn_data> b_SurfelsSpawnData;
[[vk::binding(SURFEL_LIGHTING_DATA_IN_BINDING, 0)]]
RWStructuredBuffer<surfel_lighting_data> b_InSurfelsLighting;
[[vk::binding(SURFEL_LAST_USAGE_BINDING, 0)]]
RWStructuredBuffer<uint> b_SurfelsLastUsage;

struct push_constants
{
    uint srcElements;
    uint randomSeed;
    uint currentTimestamp;
};

[[vk::push_constant]]
push_constants c_PushConstants;

bool stack_allocate(out uint surfelId)
{
    int prev;
    InterlockedAdd(b_SurfelsStackCounter[0], -1, prev);

    if (prev <= 0)
    {
        int unused;
        InterlockedAdd(b_SurfelsStackCounter[0], 1, unused);
        surfelId = 0u;
        return false;
    }

    surfelId = b_SurfelsStack[uint(prev - 1)];
    return true;
}

[shader("compute")]
[numthreads(oblo.subgroup_size, 1, 1)]
void main(uint3 dispatchThreadId: SV_DispatchThreadID)
{
    const uint globalIndex = dispatchThreadId.x;

    if (globalIndex >= c_PushConstants.srcElements)
    {
        return;
    }

    uint seed = random_seed(c_PushConstants.randomSeed, globalIndex);

    if (random_uniform_1d(seed) < 0.4f)
    {
        return;
    }

    const surfel_tile_data tile = b_TileCoverage[globalIndex];

    if (tile.worstPixelCoverage < 0.0015f && ecs_entity_is_valid(tile.spawnData.entity))
    {
        uint newSurfelId;

        if (stack_allocate(newSurfelId))
        {
            surfel_spawn_data sd = tile.spawnData;
            sd.spawnTimestamp = c_PushConstants.currentTimestamp;
            b_SurfelsSpawnData[newSurfelId] = sd;
            b_SurfelsLastUsage[newSurfelId] = c_PushConstants.currentTimestamp;
            b_InSurfelsLighting[newSurfelId] = surfel_lighting_data_new();
        }
    }
}
