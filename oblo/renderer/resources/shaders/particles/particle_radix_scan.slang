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
RWStructuredBuffer<uint> b_GroupHist;
[[vk::binding(1, 0)]]
RWStructuredBuffer<uint> b_GlobalHist;

groupshared uint s_Scan[256];

[shader("compute")]
[numthreads(256, 1, 1)]
void main(uint3 groupThreadId: SV_GroupThreadID)
{
    const uint bin = groupThreadId.x;

    // 1. Exclusive prefix sum over the 256 global bin totals.
    const uint total = b_GlobalHist[bin];
    s_Scan[bin] = total;
    GroupMemoryBarrierWithGroupSync();

    for (uint offset = 1u; offset < 256u; offset <<= 1u)
    {
        const uint val = bin >= offset ? s_Scan[bin - offset] : 0u;
        GroupMemoryBarrierWithGroupSync();
        s_Scan[bin] += val;
        GroupMemoryBarrierWithGroupSync();
    }

    uint runningOffset = s_Scan[bin] - total;

    // Reset global histogram for the next radix pass.
    b_GlobalHist[bin] = 0u;

    // 2. Exclusive prefix sum across workgroups for this bin.
    const uint numGroups = pc_Params.numGroups;
    for (uint g = 0u; g < numGroups; ++g)
    {
        const uint slot = g * 256u + bin;
        const uint c = b_GroupHist[slot];
        b_GroupHist[slot] = runningOffset;
        runningOffset += c;
    }
}