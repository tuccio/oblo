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
ConstantBuffer<particle_fog_params> b_FogClusterParams;
[[vk::binding(1, 0)]]
RWStructuredBuffer<particle_fog_cluster> b_Clusters;

[shader("compute")]
[numthreads(64, 1, 1)]
void main(uint3 dispatchThreadId: SV_DispatchThreadID)
{
    const uint idx = dispatchThreadId.x;
    if (idx >= b_FogClusterParams.totalClusters)
    {
        return;
    }

    particle_fog_cluster c;
    c.r = 0u;
    c.g = 0u;
    c.b = 0u;
    c.count = 0u;
    b_Clusters[idx] = c;
}