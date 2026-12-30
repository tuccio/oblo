import fog.fog_common;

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
ConstantBuffer<fog_settings> b_FogSettings;
[[vk::binding(1, 0)]]
ConstantBuffer<particle_fog_params> b_FogClusterParams;
[[vk::binding(2, 0)]]
StructuredBuffer<particle_fog_cluster> b_Clusters;
[[vk::binding(3, 0), vk::image_format("rgba16f")]]
RWTexture3D<float4> t_OutScatteringVolume;

float3 load_cluster_radiance(int3 coord, uint3 cSize, float invScale)
{
    if (any(coord < int3(0)) || any(coord >= int3(cSize)))
    {
        return float3(0.0f);
    }

    const uint idx = uint(coord.x) + uint(coord.y) * cSize.x + uint(coord.z) * cSize.x * cSize.y;
    const particle_fog_cluster c = b_Clusters[idx];
    if (c.count == 0u)
    {
        return float3(0.0f);
    }

    return float3(float(c.r), float(c.g), float(c.b)) * invScale;
}

[shader("compute")]
[numthreads(4, 4, 4)]
void main(uint3 dispatchThreadId: SV_DispatchThreadID)
{
    if (any(dispatchThreadId >= b_FogSettings.gridSize))
    {
        return;
    }

    const uint3 cSize = b_FogClusterParams.clusterGridSize;
    const float3 uvw = (float3(dispatchThreadId) + 0.5f) / float3(b_FogSettings.gridSize);
    const float3 clusterPos = uvw * float3(cSize) - 0.5f;
    const int3 c0 = int3(floor(clusterPos));
    const float3 f = frac(clusterPos);
    const float invScale = 1.0f / max(b_FogClusterParams.fixedScale, 1.0f);

    const float3 c000 = load_cluster_radiance(c0 + int3(0, 0, 0), cSize, invScale);
    const float3 c100 = load_cluster_radiance(c0 + int3(1, 0, 0), cSize, invScale);
    const float3 c010 = load_cluster_radiance(c0 + int3(0, 1, 0), cSize, invScale);
    const float3 c110 = load_cluster_radiance(c0 + int3(1, 1, 0), cSize, invScale);
    const float3 c001 = load_cluster_radiance(c0 + int3(0, 0, 1), cSize, invScale);
    const float3 c101 = load_cluster_radiance(c0 + int3(1, 0, 1), cSize, invScale);
    const float3 c011 = load_cluster_radiance(c0 + int3(0, 1, 1), cSize, invScale);
    const float3 c111 = load_cluster_radiance(c0 + int3(1, 1, 1), cSize, invScale);

    const float3 x00 = lerp(c000, c100, f.x);
    const float3 x10 = lerp(c010, c110, f.x);
    const float3 x01 = lerp(c001, c101, f.x);
    const float3 x11 = lerp(c011, c111, f.x);
    const float3 y0 = lerp(x00, x10, f.y);
    const float3 y1 = lerp(x01, x11, f.y);
    const float3 gathered = lerp(y0, y1, f.z);

    if (any(isnan(gathered)) || any(isinf(gathered)) || max(gathered.x, max(gathered.y, gathered.z)) <= 1e-6f)
    {
        return;
    }

    const float4 rawCurrent = t_OutScatteringVolume[dispatchThreadId];
    const float4 current =
        any(isnan(rawCurrent)) || any(isinf(rawCurrent)) ? float4(0.0f) : max(rawCurrent, float4(0.0f));
    const float3 scattering = max(b_FogSettings.scattering, float3(current.a * 0.5f));
    const float3 added = max(gathered * b_FogClusterParams.intensity * scattering, float3(0.0f));
    t_OutScatteringVolume[dispatchThreadId] = float4(current.rgb + added, current.a);
}
