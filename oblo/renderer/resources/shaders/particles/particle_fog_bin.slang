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
[[vk::binding(7, 0)]]
ConstantBuffer<particle_frame_params> b_Params;

uint get_max_cluster_fixed()
{
    const float maxFixed = min(64000.0f * max(b_FogClusterParams.fixedScale, 1.0f), 2147483647.0f);
    return uint(maxFixed);
}

void interlocked_add_saturate(inout uint target, uint value, uint maxValue)
{
    uint prev;
    InterlockedAdd(target, value, prev);
    if (prev > maxValue - value)
    {
        // Maybe we could just assign here
        InterlockedMax(target, maxValue);
    }
}

void add_to_cluster(uint3 coord, uint3 cSize, uint3 fixedRgb, uint maxValue)
{
    const uint clusterIdx = coord.x + coord.y * cSize.x + coord.z * cSize.x * cSize.y;
    interlocked_add_saturate(b_Clusters[clusterIdx].r, fixedRgb.x, maxValue);
    interlocked_add_saturate(b_Clusters[clusterIdx].g, fixedRgb.y, maxValue);
    interlocked_add_saturate(b_Clusters[clusterIdx].b, fixedRgb.z, maxValue);
    InterlockedAdd(b_Clusters[clusterIdx].count, 1u);
}

void splat_world_point(float3 worldPos, float3 radiance, float radiusWorld, float nearPlane, float farPlane)
{
    if (any(isnan(worldPos)) || any(isinf(worldPos)) || any(isnan(radiance)) || any(isinf(radiance)))
    {
        return;
    }

    const float4 clip = mul(b_CameraBuffer.viewProjection, float4(worldPos, 1.0f));
    if (clip.w <= 0.0f || clip.w < nearPlane || clip.w > farPlane || isnan(clip.w) || isinf(clip.w))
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
    const int3 center = clamp(int3(float3(uv, sliceNorm) * float3(cSize)), int3(0), int3(cSize) - 1);

    // Estimate cluster-space spread from particle world radius.
    const float depthSpan = max(log(farPlane / nearPlane), 1e-4f);
    const float rUV = radiusWorld / max(clip.w * 2.0f, 1e-3f);
    const float rSlice = (radiusWorld / max(clip.w, 1e-3f)) / depthSpan;
    const bool spreadX = rUV * float(cSize.x) >= 0.5f;
    const bool spreadY = rUV * float(cSize.y) >= 0.5f;
    const bool spreadZ = rSlice * float(cSize.z) >= 0.5f;

    const float neighborCount = (spreadX ? 2.0f : 0.0f) + (spreadY ? 2.0f : 0.0f) + (spreadZ ? 2.0f : 0.0f);
    const float centerWeight = 1.0f / (1.0f + neighborCount * 0.5f);
    const float neighborWeight = 0.5f * centerWeight;

    const uint maxFixed = get_max_cluster_fixed();
    const float maxFixedF = float(maxFixed);
    const uint3 centerRgb =
        uint3(clamp(radiance * centerWeight * b_FogClusterParams.fixedScale, float3(0.0f), float3(maxFixedF)));
    add_to_cluster(uint3(center), cSize, centerRgb, maxFixed);

    if (neighborCount > 0.0f)
    {
        const uint3 neighborRgb =
            uint3(clamp(radiance * neighborWeight * b_FogClusterParams.fixedScale, float3(0.0f), float3(maxFixedF)));

        if (spreadX)
        {
            if (center.x > 0)
            {
                add_to_cluster(uint3(center + int3(-1, 0, 0)), cSize, neighborRgb, maxFixed);
            }
            if (center.x + 1 < int(cSize.x))
            {
                add_to_cluster(uint3(center + int3(1, 0, 0)), cSize, neighborRgb, maxFixed);
            }
        }

        if (spreadY)
        {
            if (center.y > 0)
            {
                add_to_cluster(uint3(center + int3(0, -1, 0)), cSize, neighborRgb, maxFixed);
            }
            if (center.y + 1 < int(cSize.y))
            {
                add_to_cluster(uint3(center + int3(0, 1, 0)), cSize, neighborRgb, maxFixed);
            }
        }

        if (spreadZ)
        {
            if (center.z > 0)
            {
                add_to_cluster(uint3(center + int3(0, 0, -1)), cSize, neighborRgb, maxFixed);
            }
            if (center.z + 1 < int(cSize.z))
            {
                add_to_cluster(uint3(center + int3(0, 0, 1)), cSize, neighborRgb, maxFixed);
            }
        }
    }
}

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

    const float nearPlane = fog_near_plane(b_CameraBuffer);
    const float farPlane = fog_far_plane(b_CameraBuffer, b_FogSettings);
    const float3 rawRadiance = max(p.color.rgb, float3(0.0f)) * (p.emissive * p.color.a);
    if (any(isnan(rawRadiance)) || any(isinf(rawRadiance)))
    {
        return;
    }
    const float3 radiance = clamp(rawRadiance, float3(0.0f), float3(64000.0f));
    const float radiusWorld = max(p.size * 0.5f, 0.0f);

    if (b_Params.alignment == particle_alignment.velocity_stretched)
    {
        const float speed = length(p.velocity);
        const float stretchLen = p.size + speed * max(0.0f, b_Params.stretchFactor);

        if (speed > 1e-4f && stretchLen > p.size * 1.1f)
        {
            const float3 dir = p.velocity / speed;
            const float halfLen = 0.5f * stretchLen;
            const float3 sampleRad = radiance * (1.0f / 3.0f);
            splat_world_point(p.position - dir * halfLen, sampleRad, radiusWorld, nearPlane, farPlane);
            splat_world_point(p.position, sampleRad, radiusWorld, nearPlane, farPlane);
            splat_world_point(p.position + dir * halfLen, sampleRad, radiusWorld, nearPlane, farPlane);
            return;
        }
    }

    splat_world_point(p.position, radiance, radiusWorld, nearPlane, farPlane);
}
