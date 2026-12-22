struct ui_instance
{
    float4 rect;
    float4 color;
    float4 borderColor;
    float4 cornerRadius;
    float4 uvRect;
    uint textureId;
    float borderWidth;
    uint flags;
    uint _pad0;
};

[[vk::binding(0, 0)]] StructuredBuffer<ui_instance> b_ElementsData;

struct push_constants
{
    uint2 g_Resolution;
};

[[vk::push_constant]] push_constants c_PushConstants;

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

[shader("vertex")]
vs_output main(uint vertexIndex : SV_VulkanVertexID, uint instanceIndex : SV_VulkanInstanceID)
{
    const ui_instance e = b_ElementsData[instanceIndex];
    const uint flagLine = 2u;
    const uint flagTriangle = 4u;

    vs_output out;
    float2 pos = float2(0.0f);
    out.color = e.color;
    out.borderColor = e.borderColor;
    out.cornerRadius = e.cornerRadius;
    out.borderWidth = e.borderWidth;
    out.uv = float2(0.0f);
    out.textureId = e.textureId;
    out.flags = e.flags;

    if ((e.flags & flagLine) != 0u)
    {
        const float2 p0 = e.rect.xy;
        const float2 p1 = e.rect.zw;
        const float2 delta = p1 - p0;
        const float len = max(length(delta), 0.0001f);
        const float2 dir = delta / len;
        const float2 perp = float2(-dir.y, dir.x);
        const float halfThick = max(e.borderWidth * 0.5f, 0.5f);
        const float pad = halfThick + 1.5f;

        const float2 corners[4] = {
            p0 - dir * pad - perp * pad,
            p0 - dir * pad + perp * pad,
            p1 + dir * pad + perp * pad,
            p1 + dir * pad - perp * pad
        };

        pos = corners[vertexIndex];
        const float2 local = pos - (p0 + p1) * 0.5f;
        out.localPos = float2(dot(local, dir), dot(local, perp));
        out.halfSize = float2(len * 0.5f, halfThick);
    }
    else if ((e.flags & flagTriangle) != 0u)
    {
        const float2 verts[4] = { e.rect.xy, e.rect.zw, e.uvRect.xy, e.uvRect.xy };
        pos = verts[vertexIndex];
        out.localPos = float2(0.0f);
        out.halfSize = float2(1.0f);
    }
    else
    {
        const float2 offsets[4] = { float2(0.0f, 0.0f), float2(0.0f, 1.0f), float2(1.0f, 1.0f), float2(1.0f, 0.0f) };
        pos = e.rect.xy + offsets[vertexIndex] * e.rect.zw;
        out.localPos = pos - (e.rect.xy + e.rect.zw * 0.5f);
        out.halfSize = e.rect.zw * 0.5f;
        out.uv = e.uvRect.xy + offsets[vertexIndex] * e.uvRect.zw;
    }

    const float2 ndc = pos / float2(c_PushConstants.g_Resolution) * 2.0f - 1.0f;
    out.position = float4(ndc, 0.0f, 1.0f);
    return out;
}
