module textures;

public static const uint OBLO_SAMPLER_LINEAR_REPEAT = 0u;
public static const uint OBLO_SAMPLER_LINEAR_CLAMP_EDGE = 1u;
public static const uint OBLO_SAMPLER_LINEAR_CLAMP_BLACK = 2u;
public static const uint OBLO_SAMPLER_LINEAR_CLAMP_WHITE = 3u;
public static const uint OBLO_SAMPLER_NEAREST = 4u;
public static const uint OBLO_SAMPLER_ANISOTROPIC = 5u;

[[vk::binding(32, 1)]]
public SamplerState g_Samplers[];

[[vk::binding(33, 2)]]
public Texture2D<float4> g_Textures2D[];

public uint texture_get_index(uint textureId)
{
    // 4 bits reserved for generation id
    const uint generationBits = 4u;
    const uint mask = ~0u >> generationBits;
    return textureId & mask;
}

public float4 texture_sample_2d(uint textureId, uint samplerId, float2 uv)
{
    const uint textureIndex = NonUniformResourceIndex(texture_get_index(textureId));
    return g_Textures2D[textureIndex].Sample(g_Samplers[samplerId], uv);
}

public float4 texture_sample_2d_lod(uint textureId, uint samplerId, float2 uv, float lod)
{
    const uint textureIndex = NonUniformResourceIndex(texture_get_index(textureId));
    return g_Textures2D[textureIndex].SampleLevel(g_Samplers[samplerId], uv, lod);
}

public float4 texture_sample_2d_grad(uint textureId, uint samplerId, float2 uv, float2 uvDDX, float2 uvDDY)
{
    const uint textureIndex = NonUniformResourceIndex(texture_get_index(textureId));
    return g_Textures2D[textureIndex].SampleGrad(g_Samplers[samplerId], uv, uvDDX, uvDDY);
}
