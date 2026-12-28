struct radix_pass_params
{
    uint sortCount;
    uint numGroups;
    uint shift;
    uint _padding;
};

[[vk::push_constant]]
ConstantBuffer<radix_pass_params> pc_Params;

[[vk::binding(0, 0)]]
StructuredBuffer<uint> b_KeysIn;
[[vk::binding(1, 0)]]
StructuredBuffer<uint> b_ValsIn;
[[vk::binding(2, 0)]]
StructuredBuffer<uint> b_GroupOffsets;
[[vk::binding(3, 0)]]
RWStructuredBuffer<uint> b_KeysOut;
[[vk::binding(4, 0)]]
RWStructuredBuffer<uint> b_ValsOut;

groupshared uint s_Bins[256];

[shader("compute")]
[numthreads(256, 1, 1)]
void main(uint3 dispatchThreadId: SV_DispatchThreadID, uint3 groupId: SV_GroupID, uint3 groupThreadId: SV_GroupThreadID)
{
    const uint tid = groupThreadId.x;
    const uint gid = groupId.x;
    const uint idx = dispatchThreadId.x;
    const bool valid = idx < pc_Params.sortCount;

    uint key = 0xFFFFFFFFu;
    uint bin = 0xFFFFFFFFu;

    if (valid)
    {
        key = b_KeysIn[idx];
        bin = (key >> pc_Params.shift) & 0xFFu;
    }

    s_Bins[tid] = bin;
    GroupMemoryBarrierWithGroupSync();

    if (valid)
    {
        // Deterministic stable rank within the 256-thread group.
        uint localRank = 0u;
        for (uint t = 0u; t < tid; ++t)
        {
            localRank += (s_Bins[t] == bin) ? 1u : 0u;
        }

        const uint dst = b_GroupOffsets[gid * 256u + bin] + localRank;
        b_KeysOut[dst] = key;
        b_ValsOut[dst] = b_ValsIn[idx];
    }
}