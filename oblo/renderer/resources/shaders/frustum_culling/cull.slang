import renderer.camera;
import renderer.config;
import renderer.constants;
import renderer.geometry.intersection;
import renderer.geometry.volumes;
import renderer.instances;
import renderer.meshes.mesh_data;
import renderer.meshes.mesh_handle;
import renderer.meshes.mesh_table;
import renderer.transform;

[[vk::binding(0, 0)]] ConstantBuffer<camera_buffer> b_CameraBuffer;
[[vk::binding(10, 0)]] RWStructuredBuffer<uint> b_OutDrawCount;
[[vk::binding(11, 0)]] RWStructuredBuffer<uint> b_PreCullingIdMap;

struct push_constants
{
    uint instanceTableId;
    uint numberOfDraws;
};

[[vk::push_constant]] push_constants c_PushConstants;

aabb transform_aabb(aabb box, float4x4 m)
{
    float3 corners[8];
    corners[0] = float3(box.min.x, box.min.y, box.min.z);
    corners[1] = float3(box.max.x, box.min.y, box.min.z);
    corners[2] = float3(box.min.x, box.max.y, box.min.z);
    corners[3] = float3(box.max.x, box.max.y, box.min.z);
    corners[4] = float3(box.min.x, box.min.y, box.max.z);
    corners[5] = float3(box.max.x, box.min.y, box.max.z);
    corners[6] = float3(box.min.x, box.max.y, box.max.z);
    corners[7] = float3(box.max.x, box.max.y, box.max.z);

    aabb res;
    res.min = float3(float_positive_infinity());
    res.max = float3(float_negative_infinity());

    for (uint i = 0u; i < 8u; ++i)
    {
        const float3 p = mul(m, float4(corners[i], 1.0f)).xyz;
        res.min = min(res.min, p);
        res.max = max(res.max, p);
    }

    return res;
}

[shader("compute")]
[numthreads(oblo.subgroup_size, 1, 1)]
void main(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    const uint drawId = dispatchThreadId.x;

    if (drawId >= c_PushConstants.numberOfDraws)
    {
        return;
    }

    const mesh_handle meshHandle = get_instance_data(c_PushConstants.instanceTableId, MeshHandles, drawId);

    if (meshHandle.value == 0u)
    {
        return;
    }

    const transform instanceTransform = get_instance_data(c_PushConstants.instanceTableId, TransformBuffer, drawId);
    const mesh_table table = mesh_table_fetch(meshHandle);
    const uint meshIndex = mesh_handle_as_index(meshHandle);

    const aabb msBox = mesh_get_aabb(table, meshIndex);
    const aabb wsBox = transform_aabb(msBox, instanceTransform.localToWorld);

    if (!intersects_or_contains(b_CameraBuffer.frustum, wsBox))
    {
        return;
    }

    uint index;
    InterlockedAdd(b_OutDrawCount[0], 1u, index);
    b_PreCullingIdMap[index] = drawId;
}
