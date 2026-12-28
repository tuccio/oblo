import particles.particle_common;
import renderer.camera;

struct radix_init_params
{
    uint sortCount;
    uint3 _padding;
};

[[vk::push_constant]]
ConstantBuffer<radix_init_params> pc_Params;

[[vk::binding(0, 0)]]
ConstantBuffer<camera_buffer> b_CameraBuffer;
[[vk::binding(1, 0)]]
StructuredBuffer<particle> b_Particles;
[[vk::binding(2, 0)]]
StructuredBuffer<uint> b_AliveList;
[[vk::binding(3, 0)]]
StructuredBuffer<particle_indirect_args> b_IndirectArgs;
[[vk::binding(4, 0)]]
RWStructuredBuffer<uint> b_KeysOut;
[[vk::binding(5, 0)]]
RWStructuredBuffer<uint> b_ValsOut;

// Converts an IEEE-754 float to a uint key whose unsigned order matches descending float order (back-to-front).
uint float_to_sortable_uint_desc(float f)
{
    const uint bits = asuint(f);
    const uint asc = (bits & 0x80000000u) != 0u ? ~bits : (bits ^ 0x80000000u);
    return ~asc;
}

[shader("compute")]
[numthreads(256, 1, 1)]
void main(uint3 dispatchThreadId: SV_DispatchThreadID)
{
    const uint idx = dispatchThreadId.x;
    if (idx >= pc_Params.sortCount)
    {
        return;
    }

    const uint aliveCount = b_IndirectArgs[0].instanceCount;
    if (idx < aliveCount)
    {
        const uint particleIndex = b_AliveList[idx];
        const particle p = b_Particles[particleIndex];
        const float viewDepth = -mul(b_CameraBuffer.view, float4(p.position, 1.0f)).z;
        b_KeysOut[idx] = float_to_sortable_uint_desc(viewDepth);
        b_ValsOut[idx] = particleIndex;
    }
    else
    {
        // Sentinel sorts after all valid particles in unsigned ascending order (= farthest-first).
        b_KeysOut[idx] = 0xFFFFFFFFu;
        b_ValsOut[idx] = 0u;
    }
}