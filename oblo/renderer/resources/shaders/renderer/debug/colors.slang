module colors;

public float3 debug_color_map(uint value)
{
    float3 colors[13];
    colors[0] = float3(0.388f, 0.431f, 0.980f);
    colors[1] = float3(0.937f, 0.329f, 0.231f);
    colors[2] = float3(0.000f, 0.800f, 0.588f);
    colors[3] = float3(0.671f, 0.388f, 0.980f);
    colors[4] = float3(1.000f, 0.631f, 0.353f);
    colors[5] = float3(0.098f, 0.827f, 0.953f);
    colors[6] = float3(1.000f, 0.400f, 0.572f);
    colors[7] = float3(0.714f, 0.910f, 0.502f);
    colors[8] = float3(1.000f, 0.592f, 1.000f);
    colors[9] = float3(0.996f, 0.796f, 0.322f);
    colors[10] = float3(0.122f, 0.467f, 0.706f);
    colors[11] = float3(0.090f, 0.741f, 0.753f);
    colors[12] = float3(0.616f, 0.000f, 1.000f);
    return colors[value % 13u];
}

public float3 debug_color_map(float t)
{
    t = clamp(t, 0.0f, 1.0f);

    const float4 kRedVec4 = float4(0.13013628f, 0.01228611f, -0.12644665f, 0.0f);
    const float4 kGreenVec4 = float4(0.08473612f, -0.36036449f, 1.00093811f, -0.00623720f);
    const float4 kBlueVec4 = float4(0.23704089f, -0.01417262f, 0.11912573f, -0.00067326f);

    const float4 kRedCoeffs = float4(0.00000000f, 0.50338712f, 0.42356799f, 0.19761808f);
    const float4 kGreenCoeffs = float4(0.00000000f, 0.30734529f, 0.22668336f, 0.33016341f);
    const float4 kBlueCoeffs = float4(0.00000000f, 0.31380194f, 0.22656971f, 0.27229275f);

    const float4 tVec4 = float4(1.0f, t, t * t, t * t * t);

    return float3(
        dot(tVec4, kRedVec4) + dot(tVec4, kRedCoeffs),
        dot(tVec4, kGreenVec4) + dot(tVec4, kGreenCoeffs),
        dot(tVec4, kBlueVec4) + dot(tVec4, kBlueCoeffs));
}

public float3 debug_color_map_jet(float x)
{
    float3 c;

    if (x < 0.25f)
    {
        c = float3(0.0f, 4.0f * x, 1.0f);
    }
    else if (x < 0.5f)
    {
        c = float3(0.0f, 1.0f, 1.0f + 4.0f * (0.25f - x));
    }
    else if (x < 0.75f)
    {
        c = float3(4.0f * (x - 0.5f), 1.0f, 0.0f);
    }
    else
    {
        c = float3(1.0f, 1.0f + 4.0f * (0.75f - x), 0.0f);
    }

    return max(float3(0.0f), c);
}
