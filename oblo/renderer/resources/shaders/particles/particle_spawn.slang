import particles.particle_common;
import particle_graph;

[[vk::binding(0, 0)]]
ConstantBuffer<particle_frame_params> b_Params;
[[vk::binding(1, 0)]]
RWStructuredBuffer<particle> b_Particles;
[[vk::binding(2, 0)]]
RWStructuredBuffer<uint> b_DeadList;
[[vk::binding(3, 0)]]
RWStructuredBuffer<uint> b_AliveListCurr;
[[vk::binding(4, 0)]]
RWStructuredBuffer<particle_counters> b_Counters;

[shader("compute")]
[numthreads(64, 1, 1)]
void main(uint3 dispatchThreadId: SV_DispatchThreadID)
{
    const uint spawnIndex = dispatchThreadId.x;

    if (spawnIndex >= b_Params.spawnCount)
    {
        return;
    }

    // Pop one free index from the dead list.
    uint prevDead;
    InterlockedAdd(b_Counters[0].deadCount, 0xFFFFFFFFu, prevDead);

    if (prevDead == 0u || prevDead > b_Params.capacity)
    {
        InterlockedAdd(b_Counters[0].deadCount, 1u);
        return;
    }

    const uint particleIndex = b_DeadList[prevDead - 1u];

    uint rng = (particleIndex * 1973u + b_Params.frameSeed * 9277u + spawnIndex * 26699u) | 1u;

    particle p;
    p.position = b_Params.emitterPosition;
    p.age = 0.0f;
    p.velocity = float3(0.0f, 1.0f, 0.0f);
    p.lifetime = 2.0f;
    p.color = float4(1.0f, 1.0f, 1.0f, 1.0f);
    p.size = 0.1f;
    p.rotation = 0.0f;
    p.emissive = 0.0f;
    p.seed = rng;

    particle_init(p, rng, b_Params);
    p.seed = rng;

    b_Particles[particleIndex] = p;

    uint aliveOut;
    InterlockedAdd(b_Counters[0].aliveCountNext, 1u, aliveOut);

    if (aliveOut < b_Params.capacity)
    {
        b_AliveListCurr[aliveOut] = particleIndex;
    }
}