import particles.particle_common;
import particle_graph;

[[vk::binding(0, 0)]]
ConstantBuffer<particle_frame_params> b_Params;
[[vk::binding(1, 0)]]
RWStructuredBuffer<particle> b_Particles;
[[vk::binding(2, 0)]]
RWStructuredBuffer<uint> b_DeadList;
[[vk::binding(3, 0)]]
StructuredBuffer<uint> b_AliveListCurr;
[[vk::binding(4, 0)]]
RWStructuredBuffer<uint> b_AliveListNext;
[[vk::binding(5, 0)]]
RWStructuredBuffer<particle_counters> b_Counters;

[shader("compute")]
[numthreads(64, 1, 1)]
void main(uint3 dispatchThreadId: SV_DispatchThreadID)
{
    const uint aliveIdx = dispatchThreadId.x;

    if (aliveIdx >= b_Counters[0].aliveCountCurr)
    {
        return;
    }

    const uint particleIndex = b_AliveListCurr[aliveIdx];
    particle p = b_Particles[particleIndex];

    uint rng = p.seed ^ (b_Params.frameSeed * 747796405u);
    bool alive = true;
    p.age += b_Params.deltaTime;

    particle_update(p, rng, alive, b_Params);
    p.seed = rng;

    if (alive && p.age < p.lifetime)
    {
        b_Particles[particleIndex] = p;

        uint outIdx;
        InterlockedAdd(b_Counters[0].aliveCountNext, 1u, outIdx);

        if (outIdx < b_Params.capacity)
        {
            b_AliveListNext[outIdx] = particleIndex;
        }
    }
    else
    {
        uint deadIdx;
        InterlockedAdd(b_Counters[0].deadCount, 1u, deadIdx);

        if (deadIdx < b_Params.capacity)
        {
            b_DeadList[deadIdx] = particleIndex;
        }
    }
}
