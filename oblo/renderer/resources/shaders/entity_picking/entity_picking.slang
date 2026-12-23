import deferred.gbuffer;
import ecs.entity;
import renderer.camera;
import renderer.instances;
import visibility.visibility_buffer;

struct picking_result
{
    float3 position;
    uint entityId;
    float3 normal;
    float _padding;
};

[[vk::binding(16, 0)]]
ConstantBuffer<camera_buffer> b_CameraBuffer;
[[vk::binding(10, 0)]]
RWStructuredBuffer<picking_result> b_OutPickingResult;
[[vk::binding(11, 0), vk::image_format("rg32ui")]]
RWTexture2D<uint2> t_InVisibilityBuffer;
[[vk::binding(12, 0)]]
Texture2D<float> t_InDepthBuffer;
[[vk::binding(13, 0), vk::image_format("rgb10_a2")]]
RWTexture2D<float4> t_InGBuffer1;

struct push_constants
{
    int2 screenPos;
};

[[vk::push_constant]]
push_constants c_PushConstants;

[shader("compute")]
[numthreads(1, 1, 1)]
void main()
{
    const uint2 visBufferData = t_InVisibilityBuffer[c_PushConstants.screenPos];
    visibility_buffer_data vb;

    if (!visibility_buffer_parse(visBufferData, vb))
    {
        picking_result empty;
        empty.position = float3(0.0f);
        empty.entityId = 0u;
        empty.normal = float3(0.0f);
        empty._padding = 0.0f;
        b_OutPickingResult[0] = empty;
        return;
    }

    uint2 resolution;
    t_InDepthBuffer.GetDimensions(resolution.x, resolution.y);

    const float depth = t_InDepthBuffer.Load(int3(c_PushConstants.screenPos, 0));
    const float3 positionWS =
        camera_unproject_world_space(b_CameraBuffer, uint2(c_PushConstants.screenPos), resolution, depth);

    gbuffer1 g1;
    gbuffer_unpack(g1, t_InGBuffer1[c_PushConstants.screenPos]);

    const ecs_entity entityId = get_instance_data(vb.instanceTableId, EntityIds, vb.instanceId);

    picking_result res;
    res.position = positionWS;
    res.entityId = entityId.id;
    res.normal = g1.normal;
    res._padding = 0.0f;
    b_OutPickingResult[0] = res;
}
