import deferred.gbuffer;
import renderer.camera;
import renderer.quad;
import renderer.utility.hash_map;
import surfels.contribution;
import surfels.surfel_data;

[[vk::binding(16, 0)]]
ConstantBuffer<camera_buffer> b_CameraBuffer;
[[vk::binding(12, 0)]]
Texture2D<float> t_InDepthBuffer;
[[vk::binding(13, 0), vk::image_format("rgb10_a2")]]
RWTexture2D<float4> t_InGBuffer1;
[[vk::binding(10, 0), vk::image_format("rgba16f")]]
RWTexture2D<float4> t_OutSurfelGI;

[[vk::binding(SURFEL_DATA_BINDING, 0)]]
StructuredBuffer<surfel_data> b_SurfelsData;
[[vk::binding(SURFEL_GRID_BINDING, 0)]]
StructuredBuffer<surfel_grid_cell> b_SurfelsGrid;
[[vk::binding(SURFEL_GRID_HEADER_BINDING, 0)]]
StructuredBuffer<surfel_grid_header> b_SurfelsGridHeader;
[[vk::binding(SURFEL_GRID_HASH_BINDING, 0)]]
StructuredBuffer<hash_map_entry> b_SurfelsGridHashMap;
[[vk::binding(SURFEL_GRID_DATA_BINDING, 0)]]
StructuredBuffer<uint> b_SurfelsGridData;
[[vk::binding(SURFEL_LIGHTING_DATA_IN_BINDING, 0)]]
StructuredBuffer<surfel_lighting_data> b_InSurfelsLighting;
[[vk::binding(SURFEL_LAST_USAGE_BINDING, 0)]]
RWStructuredBuffer<uint> b_SurfelsLastUsage;

struct push_constants
{
    uint frameIndex;
};

[[vk::push_constant]]
push_constants c_PushConstants;

[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 groupId: SV_GroupID, uint groupIndex: SV_GroupIndex)
{
    const uint2 localGroupId = quad_remap_lane_8x8(groupIndex);
    const uint2 giPos = groupId.xy * 8u + localGroupId;

    uint2 giResolution;
    t_OutSurfelGI.GetDimensions(giResolution.x, giResolution.y);

    if (giPos.x >= giResolution.x || giPos.y >= giResolution.y)
    {
        return;
    }

    uint2 fullResolution;
    t_InDepthBuffer.GetDimensions(fullResolution.x, fullResolution.y);

    const uint2 jitterOffset = uint2(c_PushConstants.frameIndex & 1u, (c_PushConstants.frameIndex >> 1u) & 1u);
    uint2 screenPos = min(giPos * 2u + jitterOffset, fullResolution - 1u);

    float depth = t_InDepthBuffer.Load(int3(screenPos, 0));

    // If the top-left pixel of the 2x2 block is sky, try the other 3 pixels to avoid dark silhouettes.
    if (camera_depth_no_hit(depth))
    {
        static const uint2 offsets[3] = { uint2(1u, 0u), uint2(0u, 1u), uint2(1u, 1u) };
        [unroll]
        for (uint i = 0u; i < 3u; ++i)
        {
            const uint2 candidatePos = min(giPos * 2u + offsets[i], fullResolution - 1u);
            const float candidateDepth = t_InDepthBuffer.Load(int3(candidatePos, 0));
            if (!camera_depth_no_hit(candidateDepth))
            {
                screenPos = candidatePos;
                depth = candidateDepth;
                break;
            }
        }
    }

    if (camera_depth_no_hit(depth))
    {
        t_OutSurfelGI[giPos] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }

    const float3 positionWS = camera_unproject_world_space(b_CameraBuffer, screenPos, fullResolution, depth);

    gbuffer1 g1;
    gbuffer_unpack(g1, t_InGBuffer1[screenPos]);

    const bool updateUsage = ((giPos.x | giPos.y) & 1u) == 0u;

    const float3 giContribution = surfel_calculate_contribution(positionWS,
        g1.normal,
        0u,
        b_SurfelsData,
        b_SurfelsGrid,
        b_SurfelsGridHeader,
        b_SurfelsGridHashMap,
        b_SurfelsGridData,
        b_InSurfelsLighting,
        b_SurfelsLastUsage,
        updateUsage);

    t_OutSurfelGI[giPos] = float4(giContribution, 1.0f);
}
