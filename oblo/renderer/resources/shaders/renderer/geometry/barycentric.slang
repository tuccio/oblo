module barycentric;

public struct barycentric_coords
{
    public float3 lambda;
};

public void barycentric_calculate(out barycentric_coords coords, float3 tri[3], float3 p)
{
    const float3 e0 = tri[1] - tri[0];
    const float3 e1 = tri[2] - tri[0];
    const float3 e2 = p - tri[0];

    const float d00 = dot(e0, e0);
    const float d01 = dot(e0, e1);
    const float d11 = dot(e1, e1);
    const float d20 = dot(e2, e0);
    const float d21 = dot(e2, e1);

    const float denom = d00 * d11 - d01 * d01;

    if (denom <= 1e-12f)
    {
        coords.lambda = float3(1.0f, 0.0f, 0.0f);
        return;
    }

    const float v = (d11 * d20 - d01 * d21) / denom;
    const float w = (d00 * d21 - d01 * d20) / denom;
    const float u = 1.0f - v - w;

    coords.lambda = float3(u, v, w);
}

public float barycentric_interpolate(barycentric_coords coords, float a, float b, float c)
{
    return dot(float3(a, b, c), coords.lambda);
}

public float2 barycentric_interpolate(barycentric_coords coords, float2 values[3])
{
    return coords.lambda[0] * values[0] + coords.lambda[1] * values[1] + coords.lambda[2] * values[2];
}

public float3 barycentric_interpolate(barycentric_coords coords, float3 values[3])
{
    return coords.lambda[0] * values[0] + coords.lambda[1] * values[1] + coords.lambda[2] * values[2];
}

public void barycentric_partial_derivatives(
    barycentric_coords bcDDX, barycentric_coords bcDDY, float2 v, float2 tri[3], out float2 ddx, out float2 ddy)
{
    ddx = v - barycentric_interpolate(bcDDX, tri);
    ddy = v - barycentric_interpolate(bcDDY, tri);
}

public void barycentric_partial_derivatives(
    barycentric_coords bcDDX, barycentric_coords bcDDY, float3 v, float3 tri[3], out float3 ddx, out float3 ddy)
{
    ddx = v - barycentric_interpolate(bcDDX, tri);
    ddy = v - barycentric_interpolate(bcDDY, tri);
}
