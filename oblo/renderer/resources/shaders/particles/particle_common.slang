module particle_common;

public struct particle
{
    public float3 position;
    public float age;
    public float3 velocity;
    public float lifetime;
    public float4 color;
    public float size;
    public float rotation;
    public float emissive;
    public uint seed;
    public uint emitterIndex;
    public uint _pad0;
    public uint _pad1;
    public uint _pad2;
};

public struct particle_counters
{
    public uint deadCount;
    public uint aliveCountCurr;
    public uint aliveCountNext;
    public uint spawnCount;
};

// Needs to match the C++ equivalent (except the underlying type)
public enum particle_shape : uint
{
    soft_circle,
    circle,
    rectangle,
};

// Needs to match the C++ equivalent (except the underlying type)
public enum particle_alignment : uint
{
    camera_billboard,
    velocity_stretched,
};

public struct particle_frame_params
{
    public float deltaTime;
    public float totalTime;
    public uint capacity;
    public uint frameSeed;
    public float3 emitterPosition;
    public float softFadeDistance;
    public uint spawnCount;
    public particle_shape shape;
    public particle_alignment alignment;
    public float stretchFactor;
    public uint varStride;
    public uint _pad0;
    public uint _pad1;
    public uint _pad2;
};

[[vk::binding(6, 0)]]
public StructuredBuffer<float4> b_EmitterVars;

public float4 particle_load_var(uint emitterIndex, uint varStride, uint slot)
{
    return b_EmitterVars[emitterIndex * varStride + slot];
}

public bool particle_var_bool(uint emitterIndex, uint varStride, uint slot)
{
    return asuint(particle_load_var(emitterIndex, varStride, slot).x) != 0u;
}

public int particle_var_i32(uint emitterIndex, uint varStride, uint slot)
{
    return asint(particle_load_var(emitterIndex, varStride, slot).x);
}

public uint particle_var_u32(uint emitterIndex, uint varStride, uint slot)
{
    return asuint(particle_load_var(emitterIndex, varStride, slot).x);
}

public float particle_var_f32(uint emitterIndex, uint varStride, uint slot)
{
    return particle_load_var(emitterIndex, varStride, slot).x;
}

public float2 particle_var_vec2(uint emitterIndex, uint varStride, uint slot)
{
    return particle_load_var(emitterIndex, varStride, slot).xy;
}

public float3 particle_var_vec3(uint emitterIndex, uint varStride, uint slot)
{
    return particle_load_var(emitterIndex, varStride, slot).xyz;
}

public float4 particle_var_vec4(uint emitterIndex, uint varStride, uint slot)
{
    return particle_load_var(emitterIndex, varStride, slot);
}

public struct particle_indirect_args
{
    public uint updateDispatchX;
    public uint updateDispatchY;
    public uint updateDispatchZ;
    public uint _pad0;
    public uint vertexCount;
    public uint instanceCount;
    public uint firstVertex;
    public uint firstInstance;
};

public uint particle_pcg_next(inout uint state)
{
    state = state * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

public float particle_rand_f32(inout uint state)
{
    return float(particle_pcg_next(state)) * (1.0f / 4294967296.0f);
}

public float particle_rand_range(inout uint state, float minVal, float maxVal)
{
    return lerp(minVal, maxVal, particle_rand_f32(state));
}

public float3 particle_rand_dir(inout uint state)
{
    const float z = particle_rand_range(state, -1.0f, 1.0f);
    const float theta = particle_rand_range(state, 0.0f, 6.28318530718f);
    const float r = sqrt(max(0.0f, 1.0f - z * z));
    return float3(r * cos(theta), z, r * sin(theta));
}
