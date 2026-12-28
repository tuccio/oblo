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
RWStructuredBuffer<uint> b_GroupHist;
[[vk::binding(2, 0)]]
RWStructuredBuffer<uint> b_GlobalHist;

groupshared uint s_Hist[256];

[shader("compute")]
[numthreads(256, 1, 1)]
void main(uint3 dispatchThreadId: SV_DispatchThreadID, uint3 groupId: SV_GroupID, uint3 groupThreadId: SV_GroupThreadID)
{
    const uint tid = groupThreadId.x;
    const uint gid = groupId.x;
    const uint idx = dispatchThreadId.x;

    s_Hist[tid] = 0u;
    GroupMemoryBarrierWithGroupSync();

    if (idx < pc_Params.sortCount)
    {
        const uint bin = (b_KeysIn[idx] >> pc_Params.shift) & 0xFFu;
        InterlockedAdd(s_Hist[bin], 1u);
    }

    GroupMemoryBarrierWithGroupSync();

    const uint count = s_Hist[tid];
    b_GroupHist[gid * 256u + tid] = count;
    if (count > 0u)
    {
        InterlockedAdd(b_GlobalHist[tid], count);
    }
}