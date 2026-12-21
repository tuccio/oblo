[[vk::binding(0, 0)]] [[vk::image_format("r8")]] RWTexture2D<float> t_InSourceR8;
[[vk::binding(1, 0)]] [[vk::image_format("r8")]] RWTexture2D<float> t_OutBlurredR8;

[[vk::binding(0, 0)]] [[vk::image_format("rg8")]] RWTexture2D<float2> t_InSourceRG8;
[[vk::binding(1, 0)]] [[vk::image_format("rg8")]] RWTexture2D<float2> t_OutBlurredRG8;

static const uint g_GroupSize = BLUR_GROUP_SIZE;
static const uint g_KernelDataSize = BLUR_KERNEL_DATA_SIZE;
static const uint g_ImageCacheSize = g_GroupSize + 2u * g_KernelDataSize;
static const uint g_LoadsPerThread = (g_ImageCacheSize + g_GroupSize - 1u) / g_GroupSize;

static const float g_Kernel[g_KernelDataSize] = { BLUR_KERNEL_DATA };

groupshared float2 g_ImageCache[g_ImageCacheSize];

int2 blur_apply_offset_clamp_edge<let Horizontal : bool>(int2 pixel, uint offset, int2 resolution)
{
    if (Horizontal)
    {
        return int2(max(0, min(resolution.x - 1, pixel.x + int(offset))), pixel.y);
    }
    else
    {
        return int2(pixel.x, max(0, min(resolution.y - 1, pixel.y + int(offset))));
    }
}

float2 blur_evaluate_symmetric(int pixelCacheIndex)
{
    float2 value = g_Kernel[0u] * g_ImageCache[pixelCacheIndex];

    [unroll]
    for (uint i = 1u; i < g_KernelDataSize; ++i)
    {
        value += g_Kernel[i] * g_ImageCache[pixelCacheIndex - int(i)];
    }

    [unroll]
    for (uint i = 1u; i < g_KernelDataSize; ++i)
    {
        value += g_Kernel[i] * g_ImageCache[pixelCacheIndex + int(i)];
    }

    return value;
}

void blur_dispatch<let Horizontal : bool, let Channels : uint>(
    uint3 groupId, uint3 dispatchThreadId, uint groupIndex)
{
    uint2 resolution;
    if (Channels == 1u)
    {
        t_InSourceR8.GetDimensions(resolution.x, resolution.y);
    }
    else
    {
        t_InSourceRG8.GetDimensions(resolution.x, resolution.y);
    }

    const int2 firstGroupPixel = Horizontal
        ? int2(groupId.x * g_GroupSize, groupId.y)
        : int2(groupId.x, groupId.y * g_GroupSize);
    const int2 firstPixelToLoad = Horizontal
        ? int2(firstGroupPixel.x - int(g_KernelDataSize), firstGroupPixel.y)
        : int2(firstGroupPixel.x, firstGroupPixel.y - int(g_KernelDataSize));

    [unroll]
    for (uint loadIndex = 0u; loadIndex < g_LoadsPerThread; ++loadIndex)
    {
        const uint offset = g_GroupSize * loadIndex + groupIndex;

        if (offset < g_ImageCacheSize)
        {
            const int2 coords = blur_apply_offset_clamp_edge<Horizontal>(firstPixelToLoad, offset, int2(resolution));
            if (Channels == 1u)
            {
                g_ImageCache[offset] = float2(t_InSourceR8[coords], 0.0f);
            }
            else
            {
                g_ImageCache[offset] = t_InSourceRG8[coords];
            }
        }
    }

    GroupMemoryBarrierWithGroupSync();

    const uint2 screenPos = dispatchThreadId.xy;

    if (screenPos.x >= resolution.x || screenPos.y >= resolution.y)
    {
        return;
    }

    const float2 blurred = blur_evaluate_symmetric(int(g_KernelDataSize + groupIndex));

    if (Channels == 1u)
    {
        t_OutBlurredR8[screenPos] = blurred.x;
    }
    else
    {
        t_OutBlurredRG8[screenPos] = blurred;
    }
}

[shader("compute")] [numthreads(BLUR_GROUP_SIZE, 1, 1)]
void blur_h_r8(uint3 g : SV_GroupID, uint3 t : SV_DispatchThreadID, uint i : SV_GroupIndex)
{
    blur_dispatch<true, 1u>(g, t, i);
}

[shader("compute")] [numthreads(1, BLUR_GROUP_SIZE, 1)]
void blur_v_r8(uint3 g : SV_GroupID, uint3 t : SV_DispatchThreadID, uint i : SV_GroupIndex)
{
    blur_dispatch<false, 1u>(g, t, i);
}

[shader("compute")] [numthreads(BLUR_GROUP_SIZE, 1, 1)]
void blur_h_rg8(uint3 g : SV_GroupID, uint3 t : SV_DispatchThreadID, uint i : SV_GroupIndex)
{
    blur_dispatch<true, 2u>(g, t, i);
}

[shader("compute")] [numthreads(1, BLUR_GROUP_SIZE, 1)]
void blur_v_rg8(uint3 g : SV_GroupID, uint3 t : SV_DispatchThreadID, uint i : SV_GroupIndex)
{
    blur_dispatch<false, 2u>(g, t, i);
}
