import deferred.gbuffer;
import renderer.quad;
import surfels.contribution;
import surfels.surfel_data;

[[vk::binding(12, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> t_InGBuffer0;
[[vk::binding(13, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> t_InGBuffer1;
[[vk::binding(10, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> t_OutSurfelGI;

[[vk::binding(SURFEL_DATA_BINDING, 0)]] StructuredBuffer<surfel_data> b_SurfelsData;
[[vk::binding(SURFEL_GRID_BINDING, 0)]] StructuredBuffer<uint> b_SurfelsGrid;
[[vk::binding(SURFEL_GRID_HASH_BINDING, 0)]] StructuredBuffer<uint> b_SurfelsGridHashMap;
[[vk::binding(SURFEL_GRID_DATA_BINDING, 0)]] StructuredBuffer<uint> b_SurfelsGridData;
[[vk::binding(SURFEL_LIGHTING_DATA_IN_BINDING, 0)]] StructuredBuffer<surfel_lighting_data> b_InSurfelsLighting;
[[vk::binding(SURFEL_LAST_USAGE_BINDING, 0)]] RWStructuredBuffer<uint> b_SurfelsLastUsage;

[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 groupId : SV_GroupID, uint groupIndex : SV_GroupIndex)
{
    const uint2 localGroupId = quad_remap_lane_8x8(groupIndex);
    const uint2 screenPos = groupId.xy * 8u + localGroupId;

    uint2 resolution;
    t_InGBuffer0.GetDimensions(resolution.x, resolution.y);

    if (screenPos.x >= resolution.x || screenPos.y >= resolution.y)
    {
        return;
    }

    gbuffer0 g0;
    gbuffer_unpack(g0, t_InGBuffer0[screenPos]);

    if (g0.roughness < 0.0f)
    {
        t_OutSurfelGI[screenPos] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }

    gbuffer1 g1;
    gbuffer_unpack(g1, t_InGBuffer1[screenPos]);

    const float3 giContribution = surfel_calculate_contribution(
        g0.position,
        g1.normal,
        0u,
        b_SurfelsData,
        b_SurfelsGrid,
        b_SurfelsGridHashMap,
        b_SurfelsGridData,
        b_InSurfelsLighting,
        b_SurfelsLastUsage);

    t_OutSurfelGI[screenPos] = float4(giContribution, 1.0f);
}
