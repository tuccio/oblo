#pragma once

public float pow2(float x)
{
    return x * x;
}

public float pow5(float x)
{
    return pow2(pow2(x)) * x;
}

public float clamp_positive(float value)
{
    return max(0.0f, value);
}

public uint round_up_div(uint numerator, uint denominator)
{
    return (numerator + denominator - 1u) / denominator;
}

public float3 pick_orthogonal(float3 N)
{
    const float3 v = N.z > -0.99f && N.z < 0.99f ? float3(0.0f, 0.0f, 1.0f) : float3(1.0f, 0.0f, 0.0f);
    return cross(N, v);
}

public bool float_equal(float lhs, float rhs, float tolerance = 1e-5f)
{
    return lhs >= rhs - tolerance && lhs <= rhs + tolerance;
}
