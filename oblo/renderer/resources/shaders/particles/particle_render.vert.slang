import particles.particle_common;
import renderer.camera;

[[vk::binding(0, 0)]]
ConstantBuffer<camera_buffer> b_CameraBuffer;
[[vk::binding(2, 0)]]
StructuredBuffer<Particle> b_Particles;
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
    const Particle p = b_Particles[particleIndex];

    const float2 corner = kQuadCorners[vertexId];
    const float c = cos(p.rotation);
    const float s = sin(p.rotation);
    const float2 rotated = float2(corner.x * c - corner.y * s, corner.x * s + corner.y * c) * p.size;

    const float3 camRight =
        normalize(float3(b_CameraBuffer.view[0][0], b_CameraBuffer.view[1][0], b_CameraBuffer.view[2][0]));
    const float3 camUp =
        normalize(float3(b_CameraBuffer.view[0][1], b_CameraBuffer.view[1][1], b_CameraBuffer.view[2][1]));

    const float3 worldPos = p.position + camRight * rotated.x + camUp * rotated.y;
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