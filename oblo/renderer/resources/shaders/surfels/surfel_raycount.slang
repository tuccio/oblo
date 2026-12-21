import renderer.config;
import surfels.surfel_data;

static const uint g_GroupSize = OBLO_SUBGROUP_SIZE * OBLO_SUBGROUP_SIZE;

#ifdef READ_SURFELS
[[vk::binding(SURFEL_DATA_BINDING, 0)]] StructuredBuffer<surfel_data> b_SurfelsData;
#else
[[vk::binding(0, 0)]] StructuredBuffer<uint> b_InBuffer;
#endif

[[vk::binding(1, 0)]] RWStructuredBuffer<uint> b_OutBuffer;

groupshared uint g_SubgroupsRayCount[g_GroupSize / OBLO_SUBGROUP_SIZE];

struct push_constants
{
    uint inElements;
};

[[vk::push_constant]] push_constants c_PushConstants;

[shader("compute")]
[numthreads(g_GroupSize, 1, 1)]
void main(uint3 dispatchThreadId : SV_DispatchThreadID, uint3 groupId : SV_GroupID, uint localIndex : SV_GroupIndex)
{
    const uint globalIndex = dispatchThreadId.x;

    if (globalIndex >= c_PushConstants.inElements)
    {
        return;
    }

#ifdef READ_SURFELS
    const uint self = b_SurfelsData[globalIndex].requestedRays;
#else
    const uint self = b_InBuffer[globalIndex];
#endif

    const uint subgroupId = localIndex / WaveGetLaneCount();
    const uint thisSubgroup = WaveActiveSum(self);

    if (WaveIsFirstLane())
    {
        g_SubgroupsRayCount[subgroupId] = thisSubgroup;
    }

    GroupMemoryBarrierWithGroupSync();

    if (localIndex >= OBLO_SUBGROUP_SIZE)
    {
        return;
    }

    const uint nthSubgroup = g_SubgroupsRayCount[WaveGetLaneIndex()];
    const uint finalRayCount = WaveActiveSum(nthSubgroup);

    if (localIndex == 0u)
    {
        b_OutBuffer[groupId.x] = finalRayCount;
    }
}
