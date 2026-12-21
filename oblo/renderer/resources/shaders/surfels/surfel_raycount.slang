import renderer.config;
import surfels.surfel_data;

static const uint g_GroupSize = oblo.subgroup_size * oblo.subgroup_size;

[[vk::binding(SURFEL_DATA_BINDING, 0)]] StructuredBuffer<surfel_data> b_SurfelsData;
[[vk::binding(0, 0)]] StructuredBuffer<uint> b_InBuffer;
[[vk::binding(1, 0)]] RWStructuredBuffer<uint> b_OutBuffer;

groupshared uint g_SubgroupsRayCount[g_GroupSize / oblo.subgroup_size];

struct push_constants
{
    uint inElements;
};

[[vk::push_constant]] push_constants c_PushConstants;

void reduce_value(uint self, uint groupIdX, uint localIndex)
{
    const uint subgroupId = localIndex / WaveGetLaneCount();
    const uint thisSubgroup = WaveActiveSum(self);

    if (WaveIsFirstLane())
    {
        g_SubgroupsRayCount[subgroupId] = thisSubgroup;
    }

    GroupMemoryBarrierWithGroupSync();

    if (localIndex >= oblo.subgroup_size)
    {
        return;
    }

    const uint nthSubgroup = g_SubgroupsRayCount[WaveGetLaneIndex()];
    const uint finalRayCount = WaveActiveSum(nthSubgroup);

    if (localIndex == 0u)
    {
        b_OutBuffer[groupIdX] = finalRayCount;
    }
}

[shader("compute")]
[numthreads(g_GroupSize, 1, 1)]
void reduce_surfels(uint3 dispatchThreadId : SV_DispatchThreadID, uint3 groupId : SV_GroupID, uint localIndex : SV_GroupIndex)
{
    const uint self = dispatchThreadId.x < c_PushConstants.inElements
        ? b_SurfelsData[dispatchThreadId.x].requestedRays
        : 0u;
    reduce_value(self, groupId.x, localIndex);
}

[shader("compute")]
[numthreads(g_GroupSize, 1, 1)]
void reduce_uints(uint3 dispatchThreadId : SV_DispatchThreadID, uint3 groupId : SV_GroupID, uint localIndex : SV_GroupIndex)
{
    const uint self = dispatchThreadId.x < c_PushConstants.inElements
        ? b_InBuffer[dispatchThreadId.x]
        : 0u;
    reduce_value(self, groupId.x, localIndex);
}
