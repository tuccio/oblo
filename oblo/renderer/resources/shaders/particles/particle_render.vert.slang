import particles.particle_common;
import renderer.camera;

[[vk::binding(0, 0)]]
ConstantBuffer<camera_buffer> b_CameraBuffer;
[[vk::binding(1, 0)]]
ConstantBuffer<particle_frame_params> b_Params;
[[vk::binding(2, 0)]]
StructuredBuffer<particle> b_Particles;
[[vk::binding(3, 0)]]
StructuredBuffer<uint> b_AliveList;

struct VertexOutput
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
    float emissive : TEXCOORD1;
    float viewDepth : TEXCOORD2;
};

static const float2 kQuadCorners[6] = {
    float2(-0.5f, -0.5f),
    float2(0.5f, -0.5f),
    float2(0.5f, 0.5f),
    float2(-0.5f, -0.5f),
    float2(0.5f, 0.5f),
    float2(-0.5f, 0.5f),
};

[shader("vertex")]
VertexOutput main(uint vertexId: SV_VertexID, uint instanceId: SV_InstanceID)
{
    const uint particleIndex = b_AliveList[instanceId];
    const particle p = b_Particles[particleIndex];

    const float2 corner = kQuadCorners[vertexId];

    const float3 camRight = normalize(b_CameraBuffer.view[0].xyz);
    const float3 camUp = normalize(b_CameraBuffer.view[1].xyz);

    float3 worldPos;

    if (b_Params.alignment == particle_alignment.velocity_stretched)
    {
        const float speed = length(p.velocity);
        const float3 camForward = normalize(b_CameraBuffer.view[2].xyz);
        const float3 upDir = speed > 1e-4f ? (p.velocity / speed) : camUp;
        float3 rightDir = cross(camForward, upDir);
        const float rightLen = length(rightDir);
        rightDir = rightLen > 1e-4f ? (rightDir / rightLen) : camRight;
        const float stretchedLen = p.size + speed * max(0.0f, b_Params.stretchFactor);
        worldPos = p.position + rightDir * (corner.x * p.size) + upDir * (corner.y * stretchedLen);
    }
    else /* if (b_Params.alignment == particle_alignment.camera_billboard) */
    {
        const float c = cos(p.rotation);
        const float s = sin(p.rotation);
        const float2 rotated = float2(corner.x * c - corner.y * s, corner.x * s + corner.y * c) * p.size;
        worldPos = p.position + camRight * rotated.x + camUp * rotated.y;
    }

    const float4 viewPos = mul(b_CameraBuffer.view, float4(worldPos, 1.0f));
    const float4 clipPos = mul(b_CameraBuffer.projection, viewPos);

    VertexOutput output;
    output.position = clipPos;
    output.uv = corner + 0.5f;
    output.color = p.color;
    output.emissive = p.emissive;
    output.viewDepth = -viewPos.z;
    return output;
}