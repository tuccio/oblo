#pragma once

#if BLUR_IMAGE_CHANNELS == 1
typedef float blur_pixel_t;
[[vk::binding(0, 0)]] [[vk::image_format("r8")]] RWTexture2D<float> t_InSource;
[[vk::binding(1, 0)]] [[vk::image_format("r8")]] RWTexture2D<float> t_OutBlurred;
#elif BLUR_IMAGE_CHANNELS == 2
typedef float2 blur_pixel_t;
[[vk::binding(0, 0)]] [[vk::image_format("rg8")]] RWTexture2D<float2> t_InSource;
[[vk::binding(1, 0)]] [[vk::image_format("rg8")]] RWTexture2D<float2> t_OutBlurred;
#else
#error "Unsupported channels count"
#endif

static const uint g_GroupSize = BLUR_GROUP_SIZE;
static const uint g_KernelDataSize = BLUR_KERNEL_DATA_SIZE;
static const uint g_ImageCacheSize = g_GroupSize + 2u * g_KernelDataSize;
static const uint g_LoadsPerThread = (g_ImageCacheSize + g_GroupSize - 1u) / g_GroupSize;

static const float g_Kernel[g_KernelDataSize] = { BLUR_KERNEL_DATA };

groupshared blur_pixel_t g_ImageCache[g_ImageCacheSize];

struct blur_context
{
    int pixelCacheIndex;
};

float blur_get_kernel(uint offset)
{
    return g_Kernel[offset];
}

blur_pixel_t blur_read_pixel_at_offset(blur_context ctx, int offset)
{
    return g_ImageCache[ctx.pixelCacheIndex + offset];
}

int2 blur_apply_offset_clamp_edge(int2 pixel, uint offset, int2 resolution)
{
#if defined(BLUR_HORIZONTAL)
    return int2(max(0, min(resolution.x - 1, pixel.x + int(offset))), pixel.y);
#elif defined(BLUR_VERTICAL)
    return int2(pixel.x, max(0, min(resolution.y - 1, pixel.y + int(offset))));
#else
#error "Must define BLUR_HORIZONTAL or BLUR_VERTICAL"
#endif
}

blur_pixel_t blur_evaluate_symmetric(blur_context ctx)
{
    blur_pixel_t value = blur_get_kernel(0u) * blur_read_pixel_at_offset(ctx, 0);

    [unroll]
    for (uint i = 1u; i < g_KernelDataSize; ++i)
    {
        value += blur_get_kernel(i) * blur_read_pixel_at_offset(ctx, -int(i));
    }

    [unroll]
    for (uint i = 1u; i < g_KernelDataSize; ++i)
    {
        value += blur_get_kernel(i) * blur_read_pixel_at_offset(ctx, int(i));
    }

    return value;
}

[shader("compute")]
#ifdef BLUR_HORIZONTAL
[numthreads(BLUR_GROUP_SIZE, 1, 1)]
#else
[numthreads(1, BLUR_GROUP_SIZE, 1)]
#endif
void main(uint3 groupId : SV_GroupID, uint3 dispatchThreadId : SV_DispatchThreadID, uint groupIndex : SV_GroupIndex)
{
    uint2 resolution;
    t_InSource.GetDimensions(resolution.x, resolution.y);

#if defined(BLUR_HORIZONTAL)
    const int2 firstGroupPixel = int2(groupId.x * g_GroupSize, groupId.y);
    const int2 firstPixelToLoad = int2(firstGroupPixel.x - int(g_KernelDataSize), firstGroupPixel.y);
#elif defined(BLUR_VERTICAL)
    const int2 firstGroupPixel = int2(groupId.x, groupId.y * g_GroupSize);
    const int2 firstPixelToLoad = int2(firstGroupPixel.x, firstGroupPixel.y - int(g_KernelDataSize));
#endif

    [unroll]
    for (uint loadIndex = 0u; loadIndex < g_LoadsPerThread; ++loadIndex)
    {
        const uint offset = g_GroupSize * loadIndex + groupIndex;

        if (offset < g_ImageCacheSize)
        {
            const int2 coords = blur_apply_offset_clamp_edge(firstPixelToLoad, offset, int2(resolution));
            g_ImageCache[offset] = t_InSource[coords];
        }
    }

    GroupMemoryBarrierWithGroupSync();

    const uint2 screenPos = dispatchThreadId.xy;

    if (screenPos.x >= resolution.x || screenPos.y >= resolution.y)
    {
        return;
    }

    blur_context ctx;
    ctx.pixelCacheIndex = int(g_KernelDataSize + groupIndex);

    t_OutBlurred[screenPos] = blur_evaluate_symmetric(ctx);
}
