#version 450 core

#extension GL_EXT_nonuniform_qualifier : require

#include <renderer/textures>

layout(location = 0) out vec4 out_Color;

layout(location = 0) in struct
{
    vec4 color;
    vec4 borderColor;
    vec4 cornerRadius;
    vec2 position;
    vec2 halfSize;
    vec2 uv;
    float borderWidth;
} in_Data;

layout(location = 7) flat in uint in_TextureID;
layout(location = 8) flat in uint in_Flags;

float rounded_box_signed_distance(in vec2 p, in vec2 halfSize, in float r)
{
    const vec2 q = abs(p) - halfSize + r;
    return length(max(q, 0)) + min(max(q.x, q.y), 0) - r;
}

void main()
{
    const uint flagRgba = 1u;
    const uint flagLine = 2u;
    const uint flagTriangle = 4u;
    const uint flagGradientH = 8u;
    const uint flagGradientV = 16u;

    if ((in_Flags & flagTriangle) != 0u)
    {
        out_Color = in_Data.color;
        return;
    }

    if ((in_Flags & flagLine) != 0u)
    {
        // Capsule SDF centered at origin along X with half-length halfSize.x and radius halfSize.y
        const vec2 q = vec2(max(abs(in_Data.position.x) - in_Data.halfSize.x, 0.0), in_Data.position.y);
        const float d = length(q) - in_Data.halfSize.y;
        const float aa = max(fwidth(d), 0.5);
        const float alpha = 1.0 - smoothstep(-aa, aa, d);
        if (alpha <= 0.0)
        {
            discard;
        }
        out_Color = vec4(in_Data.color.rgb, in_Data.color.a * alpha);
        return;
    }

    if (in_TextureID != 0u)
    {
        const uint idx = texture_get_index(in_TextureID);
        const vec4 texel =
            texture(sampler2D(g_Textures2D[nonuniformEXT(idx)], g_Samplers[OBLO_SAMPLER_LINEAR_CLAMP_EDGE]), in_Data.uv);

        if ((in_Flags & flagRgba) != 0u)
        {
            out_Color = texel * in_Data.color;
            return;
        }

        const float coverage = texel.r;
        if (coverage <= 0.0)
        {
            discard;
        }

        out_Color = vec4(in_Data.color.rgb, in_Data.color.a * coverage);
        return;
    }

    const vec4 cr = in_Data.cornerRadius;

    float r = cr.x;
    if (in_Data.position.x >= 0)
    {
        r = in_Data.position.y < 0 ? cr.y : cr.z;
    }
    else
    {
        r = in_Data.position.y < 0 ? cr.x : cr.w;
    }

    r = min(r, min(in_Data.halfSize.x, in_Data.halfSize.y));

    const float d = rounded_box_signed_distance(in_Data.position, in_Data.halfSize, r);
    const float aa = max(fwidth(d), 0.5);
    const float alpha = 1.0 - smoothstep(-aa, aa, d);

    if (alpha <= 0.0)
    {
        discard;
    }

    vec4 finalColor = in_Data.color;
    if ((in_Flags & flagGradientH) != 0u)
    {
        const float t = clamp((in_Data.position.x + in_Data.halfSize.x) / max(in_Data.halfSize.x * 2.0, 1e-4), 0.0, 1.0);
        finalColor = mix(in_Data.color, in_Data.borderColor, t);
    }
    else if ((in_Flags & flagGradientV) != 0u)
    {
        const float t = clamp((in_Data.position.y + in_Data.halfSize.y) / max(in_Data.halfSize.y * 2.0, 1e-4), 0.0, 1.0);
        finalColor = mix(in_Data.color, in_Data.borderColor, t);
    }
    else if (in_Data.borderWidth > 0.0)
    {
        const float borderMix = smoothstep(-in_Data.borderWidth - aa, -in_Data.borderWidth + aa, d);
        finalColor = mix(finalColor, in_Data.borderColor, borderMix);
    }

    out_Color = vec4(finalColor.rgb, finalColor.a * alpha);
}
