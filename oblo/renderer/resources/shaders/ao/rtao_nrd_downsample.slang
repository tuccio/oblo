[[vk::binding(0, 0)]]
Texture2D<float2> t_InMotionVectors;

[[vk::binding(1, 0)]]
[[vk::image_format("rg16f")]]
RWTexture2D<float2> t_OutMotionVectors;

struct push_constants
{
    uint frameIndex;
};

[[vk::push_constant]]
push_constants c_PushConstants;

[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 dispatchThreadId: SV_DispatchThreadID)
{
    uint2 halfRes;
    t_OutMotionVectors.GetDimensions(halfRes.x, halfRes.y);

    if (dispatchThreadId.x >= halfRes.x || dispatchThreadId.y >= halfRes.y)
    {
        return;
    }

    uint2 fullRes;
    t_InMotionVectors.GetDimensions(fullRes.x, fullRes.y);

    const uint2 jitterOffset = uint2(c_PushConstants.frameIndex & 1u, (c_PushConstants.frameIndex >> 1u) & 1u);
    const uint2 srcPos = min(dispatchThreadId.xy * 2u + jitterOffset, fullRes - 1u);

    t_OutMotionVectors[dispatchThreadId.xy] = t_InMotionVectors.Load(int3(srcPos, 0));
}
