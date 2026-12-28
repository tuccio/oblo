import fog.fog_common;
import particles.particle_common;
import renderer.camera;

struct particle_fog_params
{
    uint3 clusterGridSize;
    uint totalClusters;
    float fixedScale;
    float intensity;
    uint2 _padding;
};

struct particle_fog_cluster
{
    uint r;
    uint g;
    uint b;
    uint count;
};

[[vk::binding(0, 0)]]
ConstantBuffer<camera_buffer> b_CameraBuffer;
[[vk::binding(1, 0)]]
ConstantBuffer<fog_settings> b_FogSettings;
[[vk::binding(2, 0)]]
ConstantBuffer<particle_fog_params> b_FogClusterParams;
[[vk::binding(3, 0)]]
StructuredBuffer<particle> b_Particles;
[[vk::binding(4, 0)]]
StructuredBuffer<uint> b_AliveList;
[[vk::binding(5, 0)]]
StructuredBuffer<particle_indirect_args> b_IndirectArgs;
[[vk::binding(6, 0)]]
RWStructuredBuffer<particle_fog_cluster> b_Clusters;

[shader("compute")]
[numthreads(64, 1, 1)]
void main(uint3 dispatchThreadId: SV_DispatchThreadID)
{
    const uint aliveIdx = dispatchThreadId.x;
    if (aliveIdx >= b_IndirectArgs[0].instanceCount)
    {
        return;
    }

    const uint particleIndex = b_AliveList[aliveIdx];
    const particle p = b_Particles[particleIndex];

    if (p.emissive <= 0.0f || p.color.a <= 0.0f)
    {
        return;
    }

    const float4 clip = mul(b_CameraBuffer.viewProjection, float4(p.position, 1.0f));
    if (clip.w <= 0.0f)
    {
        return;
    }

    const float nearPlane = fog_near_plane(b_CameraBuffer);
    const float farPlane = fog_far_plane(b_CameraBuffer, b_FogSettings);

    if (clip.w < nearPlane || clip.w > farPlane)
    {
        return;
    }

    const float2 ndc = clip.xy / clip.w;
    const float2 uv = ndc * 0.5f + 0.5f;

    if (uv.x < 0.0f || uv.x > 1.0f || uv.y < 0.0f || uv.y > 1.0f)
    {
        return;
    }

    const float sliceNorm = fog_linear_depth_to_slice(clip.w, nearPlane, farPlane);
    const uint3 cSize = b_FogClusterParams.clusterGridSize;
    const uint3 coord = min(uint3(float3(uv, sliceNorm) * float3(cSize)), cSize - 1u);
    const uint clusterIdx = coord.x + coord.y * cSize.x + coord.z * cSize.x * cSize.y;

    const float3 radiance = max(p.color.rgb, float3(0.0f)) * (p.emissive * p.color.a);
    const uint3 fixedRgb = uint3(min(radiance * b_FogClusterParams.fixedScale, float3(16777215.0f)));

    InterlockedAdd(b_Clusters[clusterIdx].r, fixedRgb.x);
    InterlockedAdd(b_Clusters[clusterIdx].g, fixedRgb.y);
    InterlockedAdd(b_Clusters[clusterIdx].b, fixedRgb.z);
    InterlockedAdd(b_Clusters[clusterIdx].count, 1u);
}