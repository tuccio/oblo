import renderer.config;
import renderer.instances;
import renderer.meshes.mesh_data;
import renderer.meshes.mesh_handle;
import renderer.meshes.mesh_table;

struct vk_draw_mesh_tasks_indirect_command_ext
{
    uint groupCountX;
    uint groupCountY;
    uint groupCountZ;
};

[[vk::binding(0, 0)]] StructuredBuffer<uint> b_InDrawCount;
[[vk::binding(1, 0)]] StructuredBuffer<uint> b_PreCullingIdMap;
[[vk::binding(2, 0)]] RWStructuredBuffer<vk_draw_mesh_tasks_indirect_command_ext> b_OutDrawCallsBuffer;

struct push_constants
{
    uint instanceTableId;
};

[[vk::push_constant]] push_constants c_PushConstants;

[shader("compute")]
[numthreads(oblo.subgroup_size, 1, 1)]
void main(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    const uint drawId = dispatchThreadId.x;

    if (drawId >= b_InDrawCount[0])
    {
        return;
    }

    const uint preCullingId = b_PreCullingIdMap[drawId];
    const mesh_handle meshHandle = get_instance_data(c_PushConstants.instanceTableId, MeshHandles, preCullingId);
    const mesh_table table = mesh_table_fetch(meshHandle);

    const uint meshIndex = mesh_handle_as_index(meshHandle);
    const mesh_draw_range range = mesh_get_draw_range(table, meshIndex);

    vk_draw_mesh_tasks_indirect_command_ext drawCall;
    drawCall.groupCountX = 1u;
    drawCall.groupCountY = range.meshletCount;
    drawCall.groupCountZ = 1u;

    b_OutDrawCallsBuffer[drawId] = drawCall;
}
