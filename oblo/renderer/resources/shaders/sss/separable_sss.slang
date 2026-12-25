import renderer.camera;
import renderer.instances;
import renderer.material;
import renderer.math;
import renderer.quad;
import visibility.visibility_buffer;

[[vk::binding(16, 0)]]
ConstantBuffer<camera_buffer> b_CameraBuffer;

[[vk::binding(0, 0)]]
Texture2D<float> t_InDepthBuffer;
[[vk::binding(1, 0), vk::image_format("rgba16f")]]
RWTexture2D<float4> t_InDiffuseSSS;
[[vk::binding(2, 0), vk::image_format("rg32ui")]]
RWTexture2D<uint2> t_InVisibilityBuffer;
[[vk::binding(5, 0)]]
StructuredBuffer<uint> b_SSSTiles;

#if HORIZONTAL != 0
[[vk::binding(3, 0), vk::image_format("rgba16f")]]
RWTexture2D<float4> t_OutDiffuseSSS;
#else
[[vk::binding(3, 0), vk::image_format("rgba16f")]]
RWTexture2D<float4> t_InOutShadedImage;
#endif

// Separable Subsurface Scattering with Burley Normalized Diffusion weights.
// Dispatched indirectly over only the 8x8 tiles containing SSS pixels, and composited in-place.
//
// References:
// - J. Jimenez et al. (2015), "Separable Subsurface Scattering", Computer Graphics Forum (EGSR).
// - P. H. Christensen & B. Burley (2015), "Approximate Reflectance Profiles for Efficient Subsurface Scattering",
//   Pixar Technical Memo #15-04.
static const int kKernelRadius = 3;
static const float kOffsets[7] = { -1.0f, -0.666f, -0.333f, 0.0f, 0.333f, 0.666f, 1.0f };

float3 burley_diffusion_weight(float rNorm)
{
    const float3 d = float3(1.0f, 0.45f, 0.25f);
    const float r = max(rNorm, 0.08f);
    return (exp(-r / d) + exp(-r / (3.0f * d))) / (d * r);
}

float load_view_z(uint2 coord, uint2 resolution)
{
    float3 posWS;
    if (!camera_reconstruct_world_position(b_CameraBuffer, t_InDepthBuffer, coord, resolution, posWS))
    {
        return -1e6f;
    }
    return mul(b_CameraBuffer.view, float4(posWS, 1.0f)).z;
}

[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 groupId: SV_GroupID, uint groupIndex: SV_GroupIndex)
{
    const uint packedTile = b_SSSTiles[groupId.x];
    const uint2 tileCoord = uint2(packedTile & 0xffffu, packedTile >> 16u);
    const uint2 screenPos = tileCoord * 8u + quad_remap_lane_8x8(groupIndex);

    uint2 resolution;
    t_InDiffuseSSS.GetDimensions(resolution.x, resolution.y);

    if (screenPos.x >= resolution.x || screenPos.y >= resolution.y)
    {
        return;
    }

    const float4 centerSample = t_InDiffuseSSS[screenPos];

    if (centerSample.a <= 0.0f)
    {
#if HORIZONTAL != 0
        t_OutDiffuseSSS[screenPos] = float4(0.0f);
#endif
        return;
    }

    visibility_buffer_data vb;
    visibility_buffer_parse_instance_ids(t_InVisibilityBuffer[screenPos].x, vb);
    const gpu_material mat = get_instance_data(vb.instanceTableId, Materials, vb.instanceId);

    const float radiusWS = max(mat.subsurfaceRadius, 0.001f);
    const float centerViewZ = load_view_z(screenPos, resolution);
    const float projScale = abs(b_CameraBuffer.projection[1][1]) * 0.5f * float(resolution.y);
    const float pixelRadius = clamp(radiusWS * projScale / max(abs(centerViewZ), 0.1f), 1.0f, 24.0f);

#if HORIZONTAL != 0
    const float2 dir = float2(pixelRadius, 0.0f);
#else
    const float2 dir = float2(0.0f, pixelRadius);
#endif

    const float3 centerWeight = burley_diffusion_weight(0.0f);
    float3 sumColor = centerSample.rgb * centerWeight;
    float3 sumWeight = centerWeight;

    const float invDepthSigma = 1.0f / max(radiusWS * 1.5f, 1e-3f);

    [unroll]
    for (int i = 0; i < 7; ++i)
    {
        if (i == kKernelRadius)
        {
            continue;
        }

        const int2 sampleCoord = clamp(int2(round(float2(screenPos) + dir * kOffsets[i])),
            int2(0, 0),
            int2(resolution) - int2(1, 1));

        const float4 sampleVal = t_InDiffuseSSS[uint2(sampleCoord)];
        if (sampleVal.a <= 0.0f)
        {
            continue;
        }

        const float sampleViewZ = load_view_z(uint2(sampleCoord), resolution);
        const float depthDiff = (sampleViewZ - centerViewZ) * invDepthSigma;
        const float bilateral = exp(-pow2(depthDiff));

        const float3 w = burley_diffusion_weight(abs(kOffsets[i])) * bilateral;
        sumColor += sampleVal.rgb * w;
        sumWeight += w;
    }

    const float3 blurred = sumColor / max(sumWeight, float3(1e-5f));

#if HORIZONTAL != 0
    t_OutDiffuseSSS[screenPos] = float4(blurred, centerSample.a);
#else
    const float4 baseShaded = t_InOutShadedImage[screenPos];
    t_InOutShadedImage[screenPos] = float4(baseShaded.rgb + blurred, baseShaded.a);
#endif
}
