import ecs.entity;
import renderer.instances;
import visibility.visibility_buffer;

[[vk::binding(11, 0), vk::image_format("rgba8")]]
RWTexture2D<float4> t_InOutImage;
[[vk::binding(12, 0), vk::image_format("rg32ui")]]
RWTexture2D<uint2> t_InVisibilityBuffer;
[[vk::binding(13, 0)]]
StructuredBuffer<uint> b_SelectedEntityIds;

struct push_constants
{
    uint selectedCount;
};

[[vk::push_constant]]
push_constants c_PushConstants;

bool is_selected_pixel(int2 screenPos, int2 maxCoord)
{
    const int2 clampedPos = clamp(screenPos, int2(0, 0), maxCoord);
    const uint2 visBufferData = t_InVisibilityBuffer[clampedPos];
    visibility_buffer_data vb;

    if (!visibility_buffer_parse(visBufferData, vb))
    {
        return false;
    }

    const ecs_entity entityId = get_instance_data(vb.instanceTableId, EntityIds, vb.instanceId);

    for (uint i = 0u; i < c_PushConstants.selectedCount; ++i)
    {
        if (b_SelectedEntityIds[i] == entityId.id)
        {
            return true;
        }
    }

    return false;
}

[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 dispatchThreadId: SV_DispatchThreadID)
{
    uint2 resolution;
    t_InOutImage.GetDimensions(resolution.x, resolution.y);

    if (dispatchThreadId.x >= resolution.x || dispatchThreadId.y >= resolution.y)
    {
        return;
    }

    const int2 screenPos = int2(dispatchThreadId.xy);
    const int2 maxCoord = int2(resolution) - int2(1, 1);

    if (is_selected_pixel(screenPos, maxCoord))
    {
        return;
    }

    bool neighborSelected = false;

    [unroll]
    for (int dy = -2; dy <= 2; ++dy)
    {
        [unroll]
        for (int dx = -2; dx <= 2; ++dx)
        {
            if (dx == 0 && dy == 0)
            {
                continue;
            }

            if (dx * dx + dy * dy > 4)
            {
                continue;
            }

            if (is_selected_pixel(screenPos + int2(dx, dy), maxCoord))
            {
                neighborSelected = true;
            }
        }
    }

    if (neighborSelected)
    {
        const float4 baseColor = t_InOutImage[screenPos];
        const float3 outlineColor = float3(0.74f, 0.55f, 0.05f);
        t_InOutImage[screenPos] = float4(outlineColor, baseColor.a);
    }
}
