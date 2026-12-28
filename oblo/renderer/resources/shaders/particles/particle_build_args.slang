import particles.particle_common;

[[vk::binding(0, 0)]]
RWStructuredBuffer<particle_counters> b_Counters;
[[vk::binding(1, 0)]]
RWStructuredBuffer<particle_indirect_args> b_IndirectArgs;

[shader("compute")]
[numthreads(1, 1, 1)]
void main(uint3 dispatchThreadId: SV_DispatchThreadID)
{
    const uint aliveCount = b_Counters[0].aliveCountNext;

    b_Counters[0].aliveCountCurr = aliveCount;
    b_Counters[0].aliveCountNext = 0u;

    b_IndirectArgs[0].updateDispatchX = (aliveCount + 63u) / 64u;
    b_IndirectArgs[0].updateDispatchY = 1u;
    b_IndirectArgs[0].updateDispatchZ = 1u;
    b_IndirectArgs[0]._pad0 = 0u;

    b_IndirectArgs[0].vertexCount = 6u;
    b_IndirectArgs[0].instanceCount = aliveCount;
    b_IndirectArgs[0].firstVertex = 0u;
    b_IndirectArgs[0].firstInstance = 0u;
}