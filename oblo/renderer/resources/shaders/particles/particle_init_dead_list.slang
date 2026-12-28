import particles.particle_common;

[[vk::binding(0, 0)]]
ConstantBuffer<particle_frame_params> b_Params;
[[vk::binding(1, 0)]]
RWStructuredBuffer<uint> b_DeadList;
[[vk::binding(2, 0)]]
RWStructuredBuffer<particle_counters> b_Counters;

[shader("compute")]
[numthreads(64, 1, 1)]
void main(uint3 dispatchThreadId: SV_DispatchThreadID)
{
    const uint idx = dispatchThreadId.x;

    if (idx < b_Params.capacity)
    {
        b_DeadList[idx] = idx;
    }

    if (idx == 0u)
    {
        b_Counters[0].deadCount = b_Params.capacity;
        b_Counters[0].aliveCountCurr = 0u;
        b_Counters[0].aliveCountNext = 0u;
        b_Counters[0].spawnCount = 0u;
    }
}