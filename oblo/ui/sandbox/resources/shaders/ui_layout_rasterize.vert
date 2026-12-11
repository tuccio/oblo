#version 450 core

#include <renderer/math>

struct ui_instance
{
    vec4 rect;
    vec4 color;
    vec4 borderColor;
    vec4 cornerRadius;
    vec4 uvRect;
    uint textureId;
    float borderWidth;
    uint flags;
    uint _pad0;
};

layout(std430, binding = 0) restrict buffer readonly b_ElementsData
{
    ui_instance g_Instances[];
};

out gl_PerVertex
{
    vec4 gl_Position;
};

layout(location = 0) out struct
{
    vec4 color;
    vec4 borderColor;
    vec4 cornerRadius;
    vec2 position;
    vec2 halfSize;
    vec2 uv;
    float borderWidth;
} out_Data;

layout(location = 7) flat out uint out_TextureID;
layout(location = 8) flat out uint out_Flags;

layout(push_constant) uniform PushConstants
{
    uvec2 g_Resolution;
};

void main()
{
    const ui_instance e = g_Instances[gl_InstanceIndex];
    const uint flagLine = 2u;
    const uint flagTriangle = 4u;

    vec2 position = vec2(0.0);
    out_Data.color = e.color;
    out_Data.borderColor = e.borderColor;
    out_Data.cornerRadius = e.cornerRadius;
    out_Data.borderWidth = e.borderWidth;
    out_Data.uv = vec2(0.0);
    out_TextureID = e.textureId;
    out_Flags = e.flags;

    if ((e.flags & flagLine) != 0u)
    {
        const vec2 p0 = e.rect.xy;
        const vec2 p1 = e.rect.zw;
        const vec2 delta = p1 - p0;
        const float len = max(length(delta), 0.0001);
        const vec2 dir = delta / len;
        const vec2 perp = vec2(-dir.y, dir.x);
        const float halfThick = max(e.borderWidth * 0.5, 0.5);
        const float pad = halfThick + 1.5;

        const vec2 corners[4] = vec2[](
            p0 - dir * pad - perp * pad,
            p0 - dir * pad + perp * pad,
            p1 + dir * pad + perp * pad,
            p1 + dir * pad - perp * pad);

        position = corners[gl_VertexIndex];
        const vec2 local = position - (p0 + p1) * 0.5;
        out_Data.position = vec2(dot(local, dir), dot(local, perp));
        out_Data.halfSize = vec2(len * 0.5, halfThick);
    }
    else if ((e.flags & flagTriangle) != 0u)
    {
        const vec2 verts[4] = vec2[](e.rect.xy, e.rect.zw, e.uvRect.xy, e.uvRect.xy);
        position = verts[gl_VertexIndex];
        out_Data.position = vec2(0.0);
        out_Data.halfSize = vec2(1.0);
    }
    else
    {
        const vec2 offsets[4] = vec2[](vec2(0), vec2(0, 1), vec2(1, 1), vec2(1, 0));
        position = e.rect.xy + offsets[gl_VertexIndex] * e.rect.zw;
        out_Data.position = position - (e.rect.xy + e.rect.zw * 0.5);
        out_Data.halfSize = e.rect.zw * 0.5;
        out_Data.uv = e.uvRect.xy + offsets[gl_VertexIndex] * e.uvRect.zw;
    }

    const vec2 ndc = position / vec2(g_Resolution) * 2.0 - 1.0;
    gl_Position = vec4(ndc, 0, 1);
}
