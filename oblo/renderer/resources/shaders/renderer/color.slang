module color;

public static const float g_DisplayGamma = 2.2f;
public static const float g_InvDisplayGamma = 1.0f / g_DisplayGamma;

public float4 srgb_to_linear(uint srgb)
{
    const float4 color = float4(
        float((srgb >> 0u) & 0xffu) / 255.0f,
        float((srgb >> 8u) & 0xffu) / 255.0f,
        float((srgb >> 16u) & 0xffu) / 255.0f,
        float((srgb >> 24u) & 0xffu) / 255.0f);
    return float4(pow(max(color.xyz, float3(0.0f)), g_DisplayGamma), color.w);
}

public float3 linear_to_srgb_float(float3 linearColor)
{
    return pow(max(linearColor, float3(0.0f)), g_InvDisplayGamma);
}
