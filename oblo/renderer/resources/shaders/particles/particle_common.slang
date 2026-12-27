module particle_common;

public struct Particle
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
};

public struct ParticleCounters
{
    public uint deadCount;
    public uint aliveCountCurr;
    public uint aliveCountNext;
    public uint spawnCount;
};

public struct ParticleFrameParams
{
    public float deltaTime;
    public float totalTime;
    public uint capacity;
    public uint frameSeed;
    public float3 emitterPosition;
    public float softFadeDistance;
    public uint spawnCount;
    public uint _pad0;
    public uint _pad1;
    public uint _pad2;
};

public struct ParticleIndirectArgs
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