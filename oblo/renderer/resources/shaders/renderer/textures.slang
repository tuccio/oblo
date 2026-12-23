module textures;

public enum sampler_id : uint
{
    linear_repeat = 0u,
    linear_clamp_edge = 1u,
    linear_clamp_black = 2u,
    linear_clamp_white = 3u,
    nearest = 4u,
    anisotropic = 5u,
};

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

public float4 texture_sample_2d(uint textureId, sampler_id samplerId, float2 uv)
{
    const uint textureIndex = NonUniformResourceIndex(texture_get_index(textureId));
    return g_Textures2D[textureIndex].Sample(g_Samplers[uint(samplerId)], uv);
}

public float4 texture_sample_2d_lod(uint textureId, sampler_id samplerId, float2 uv, float lod)
{
    const uint textureIndex = NonUniformResourceIndex(texture_get_index(textureId));
    return g_Textures2D[textureIndex].SampleLevel(g_Samplers[uint(samplerId)], uv, lod);
}

public float4 texture_sample_2d_grad(uint textureId, sampler_id samplerId, float2 uv, float2 uvDDX, float2 uvDDY)
{
    const uint textureIndex = NonUniformResourceIndex(texture_get_index(textureId));
    return g_Textures2D[textureIndex].SampleGrad(g_Samplers[uint(samplerId)], uv, uvDDX, uvDDY);
}

public uint2 texture_get_dimensions_2d(uint textureId)
{
    const uint textureIndex = NonUniformResourceIndex(texture_get_index(textureId));
    uint width;
    uint height;
    g_Textures2D[textureIndex].GetDimensions(width, height);
    return uint2(width, height);
}
