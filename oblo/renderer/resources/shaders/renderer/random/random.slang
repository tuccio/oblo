module random;

/// Implementation of Tiny Encryption Algorithm.
public uint hash_tea(uint val0, uint val1)
{
    uint v0 = val0;
    uint v1 = val1;
    uint s0 = 0u;

    for (uint n = 0u; n < 16u; ++n)
    {
        s0 += 0x9e3779b9u;
        v0 += ((v1 << 4) + 0xa341316cu) ^ (v1 + s0) ^ ((v1 >> 5) + 0xc8013ea4u);
        v1 += ((v0 << 4) + 0xad90777du) ^ (v0 + s0) ^ ((v0 >> 5) + 0x7e95761eu);
    }

    return v0;
}

/// Generates a seed based on 2 independent integer values.
public uint random_seed(uint u0, uint u1)
{
    return hash_tea(u0, u1);
}

/// Implementation of PCG, takes a seed and updates it.
public uint hash_pcg(inout uint state)
{
    const uint prev = state * 747796405u + 2891336453u;
    const uint word = ((prev >> ((prev >> 28u) + 4u)) ^ prev) * 277803737u;
    state = prev;
    return (word >> 22u) ^ word;
}

/// Generates a random float in [0, 1).
public float random_uniform_1d(inout uint seed)
{
    const uint r = hash_pcg(seed);
    return asfloat(0x3f800000u | (r >> 9)) - 1.0f;
}

/// Generates a random float2 in [0, 1).
public float2 random_uniform_2d(inout uint seed)
{
    float2 r;
    r.x = random_uniform_1d(seed);
    r.y = random_uniform_1d(seed);
    return r;
}

/// Interleaved Gradient Noise (Jimenez, 2014). Returns a value in [0, 1).
public float random_ign(uint2 pixel, uint frameIndex)
{
    const float2 p = float2(pixel) + 5.588238f * float(frameIndex & 63u);
    return frac(52.9829189f * frac(dot(p, float2(0.06711056f, 0.00583715f))));
}

/// R2 low-discrepancy 2D sequence with per-pixel IGN Cranley-Patterson rotation. Returns values in [0, 1).
public float2 random_r2_2d(uint2 pixel, uint frameIndex)
{
    // Plastic constant phi_2 ~= 1.324717957244746
    const float2 a = float2(0.75487766624669276f, 0.56984029099805327f);
    const float2 spatialOffset = float2(random_ign(pixel, 0u), random_ign(pixel.yx + uint2(17u, 59u), 0u));
    return frac(spatialOffset + float(frameIndex & 255u) * a);
}
