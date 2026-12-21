import renderer.textures;

struct vs_output
{
    float4 position : SV_Position;
    [[vk::location(0)]] float4 color;
    [[vk::location(1)]] float4 borderColor;
    [[vk::location(2)]] float4 cornerRadius;
    [[vk::location(3)]] float2 localPos;
    [[vk::location(4)]] float2 halfSize;
    [[vk::location(5)]] float2 uv;
    [[vk::location(6)]] float borderWidth;
    nointerpolation [[vk::location(7)]] uint textureId;
    nointerpolation [[vk::location(8)]] uint flags;
};

float rounded_box_signed_distance(float2 p, float2 halfSize, float r)
{
    const float2 q = abs(p) - halfSize + r;
    return length(max(q, 0.0f)) + min(max(q.x, q.y), 0.0f) - r;
}

[shader("fragment")]
float4 main(vs_output input) : SV_Target0
{
    const uint flagRgba = 1u;
    const uint flagLine = 2u;
    const uint flagTriangle = 4u;
    const uint flagGradientH = 8u;
    const uint flagGradientV = 16u;

    if ((input.flags & flagTriangle) != 0u)
    {
        return input.color;
    }

    if ((input.flags & flagLine) != 0u)
    {
        const float2 q = float2(max(abs(input.localPos.x) - input.halfSize.x, 0.0f), input.localPos.y);
        const float d = length(q) - input.halfSize.y;
        const float aa = max(fwidth(d), 0.5f);
        const float alpha = 1.0f - smoothstep(-aa, aa, d);
        if (alpha <= 0.0f)
        {
            discard;
        }
        return float4(input.color.rgb, input.color.a * alpha);
    }

    if (input.textureId != 0u)
    {
        const float4 texel = texture_sample_2d(input.textureId, OBLO_SAMPLER_LINEAR_CLAMP_EDGE, input.uv);

        if ((input.flags & flagRgba) != 0u)
        {
            return texel * input.color;
        }

        const float coverage = texel.r;
        if (coverage <= 0.0f)
        {
            discard;
        }

        return float4(input.color.rgb, input.color.a * coverage);
    }

    const float4 cr = input.cornerRadius;

    float r = cr.x;
    if (input.localPos.x >= 0.0f)
    {
        r = input.localPos.y < 0.0f ? cr.y : cr.z;
    }
    else
    {
        r = input.localPos.y < 0.0f ? cr.x : cr.w;
    }

    r = min(r, min(input.halfSize.x, input.halfSize.y));

    const float d = rounded_box_signed_distance(input.localPos, input.halfSize, r);
    const float aa = max(fwidth(d), 0.5f);
    const float alpha = 1.0f - smoothstep(-aa, aa, d);

    if (alpha <= 0.0f)
    {
        discard;
    }

    float4 finalColor = input.color;
    if ((input.flags & flagGradientH) != 0u)
    {
        const float t = clamp((input.localPos.x + input.halfSize.x) / max(input.halfSize.x * 2.0f, 1e-4f), 0.0f, 1.0f);
        finalColor = lerp(input.color, input.borderColor, t);
    }
    else if ((input.flags & flagGradientV) != 0u)
    {
        const float t = clamp((input.localPos.y + input.halfSize.y) / max(input.halfSize.y * 2.0f, 1e-4f), 0.0f, 1.0f);
        finalColor = lerp(input.color, input.borderColor, t);
    }
    else if (input.borderWidth > 0.0f)
    {
        const float borderMix = smoothstep(-input.borderWidth - aa, -input.borderWidth + aa, d);
        finalColor = lerp(finalColor, input.borderColor, borderMix);
    }

    return float4(finalColor.rgb, finalColor.a * alpha);
}
