import ecs.entity;
import renderer.instances;
import visibility.visibility_buffer;

struct picking_result
{
    float3 position;
    uint entityId;
    float3 normal;
    float _padding;
};

[[vk::binding(10, 0)]] RWStructuredBuffer<picking_result> b_OutPickingResult;
[[vk::binding(11, 0)]] [[vk::image_format("rg32ui")]] RWTexture2D<uint2> t_InVisibilityBuffer;
[[vk::binding(12, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> t_InGBuffer0;
[[vk::binding(13, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> t_InGBuffer1;

struct push_constants
{
    int2 screenPos;
};

[[vk::push_constant]] push_constants c_PushConstants;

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

    const ecs_entity entityId = get_instance_data(vb.instanceTableId, EntityIds, vb.instanceId);
    const float4 gbuffer0 = t_InGBuffer0[c_PushConstants.screenPos];
    const float4 gbuffer1 = t_InGBuffer1[c_PushConstants.screenPos];

    picking_result res;
    res.position = gbuffer0.xyz;
    res.entityId = entityId.id;
    res.normal = gbuffer1.xyz;
    res._padding = 0.0f;
    b_OutPickingResult[0] = res;
}
