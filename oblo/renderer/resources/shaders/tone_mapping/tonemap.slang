module tonemap;

public float3 tonemap_reinhard_eq3(float3 x)
{
    return x / (x + 1.0f);
}

public float3 tonemap_aces_approx(float3 x)
{
    const float a = 2.51f;
    const float b = 0.03f;
    const float c = 2.43f;
    const float d = 0.59f;
    const float e = 0.14f;
    return saturate((x * (a * x + b)) / (x * (c * x + d) + e));
}

static const float3x3 g_ACESInputMat = float3x3(
    float3(0.59719f, 0.35458f, 0.04823f),
    float3(0.07600f, 0.90834f, 0.01566f),
    float3(0.02840f, 0.13383f, 0.83777f));

static const float3x3 g_ACESOutputMat = float3x3(
    float3(1.60475f, -0.53108f, -0.07367f),
    float3(-0.10208f, 1.10813f, -0.00605f),
    float3(-0.00327f, -0.07276f, 1.07602f));

float3 tonemap_aces_hill_rrt_odt_fit(float3 v)
{
    const float3 a = v * (v + 0.0245786f) - 0.000090537f;
    const float3 b = v * (0.983729f * v + 0.4329510f) + 0.238081f;
    return a / b;
}

public float3 tonemap_aces_hill(float3 x)
{
    float3 color = mul(g_ACESInputMat, x);
    color = tonemap_aces_hill_rrt_odt_fit(color);
    color = mul(g_ACESOutputMat, color);
    return saturate(color);
}
