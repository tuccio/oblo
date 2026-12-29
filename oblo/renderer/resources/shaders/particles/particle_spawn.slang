import particles.particle_common;
import particle_graph;

struct particle_spawn_request
{
    float3 emitterPosition;
    uint prefixSumEnd;
    float totalTime;
    uint seed;
    uint emitterIndex;
    uint _pad0;
};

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
[[vk::binding(5, 0)]]
StructuredBuffer<particle_spawn_request> b_SpawnRequests;

[shader("compute")]
[numthreads(64, 1, 1)]
void main(uint3 dispatchThreadId: SV_DispatchThreadID)
{
    const uint spawnIndex = dispatchThreadId.x;

    if (spawnIndex >= b_Params.spawnCount)
    {
        return;
    }

    uint requestCount;
    uint requestStride;
    b_SpawnRequests.GetDimensions(requestCount, requestStride);

    if (requestCount == 0u)
    {
        return;
    }

    uint reqIdx = 0u;
    for (uint i = 0u; i < requestCount; ++i)
    {
        if (spawnIndex < b_SpawnRequests[i].prefixSumEnd)
        {
            reqIdx = i;
            break;
        }
    }

    const particle_spawn_request req = b_SpawnRequests[reqIdx];

    // Pop one free index from the dead list.
    uint prevDead;
    InterlockedAdd(b_Counters[0].deadCount, 0xFFFFFFFFu, prevDead);

    if (prevDead == 0u || prevDead > b_Params.capacity)
    {
        InterlockedAdd(b_Counters[0].deadCount, 1u);
        return;
    }

    const uint particleIndex = b_DeadList[prevDead - 1u];

    uint rng = (particleIndex * 1973u + req.seed * 9277u + spawnIndex * 26699u) | 1u;

    particle_frame_params params = b_Params;
    params.emitterPosition = req.emitterPosition;
    params.totalTime = req.totalTime;
    params.frameSeed = req.seed;

    particle p;
    p.position = req.emitterPosition;
    p.age = 0.0f;
    p.velocity = float3(0.0f, 1.0f, 0.0f);
    p.lifetime = 2.0f;
    p.color = float4(1.0f, 1.0f, 1.0f, 1.0f);
    p.size = 0.1f;
    p.rotation = 0.0f;
    p.emissive = 0.0f;
    p.seed = rng;
    p.emitterIndex = req.emitterIndex;
    p._pad0 = 0u;
    p._pad1 = 0u;
    p._pad2 = 0u;

    particle_init(p, rng, params);
    p.seed = rng;

    b_Particles[particleIndex] = p;

    uint aliveOut;
    InterlockedAdd(b_Counters[0].aliveCountNext, 1u, aliveOut);

    if (aliveOut < b_Params.capacity)
    {
        b_AliveListCurr[aliveOut] = particleIndex;
    }
}
