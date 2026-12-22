module motion_vectors;

public float2 motion_vectors_encode(float2 ndc)
{
    return ndc;
}

public float2 motion_vectors_decode(float2 texel)
{
    return texel;
}

public float2 motion_vectors_reproject_uv(float4 texel, uint2 coords, uint2 resolution)
{
    const float2 uv = (float2(coords) + 0.5f) / float2(resolution);
    const float2 motionVector = motion_vectors_decode(texel.xy);
    return uv - motionVector * 0.5f;
}
