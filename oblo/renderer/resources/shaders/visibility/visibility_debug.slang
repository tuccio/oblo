import renderer.camera;
import renderer.debug.colors;
import renderer.geometry.barycentric;
import renderer.geometry.ray;
import renderer.instances;
import renderer.material;
import renderer.meshes.mesh_attributes;
import renderer.meshes.mesh_handle;
import renderer.meshes.mesh_indices;
import renderer.meshes.mesh_table;
import renderer.quad;
import renderer.shading.normal_mapping;
import renderer.textures;
import renderer.transform;
import visibility.visibility_buffer;
import visibility.visibility_utils;

[[vk::binding(16, 0)]] ConstantBuffer<camera_buffer> b_CameraBuffer;
[[vk::binding(11, 0)]] [[vk::image_format("rg32ui")]] RWTexture2D<uint2> t_InVisibilityBuffer;
[[vk::binding(12, 0)]] [[vk::image_format("rgba8")]] RWTexture2D<float4> t_OutShadedImage;

float4 visibility_shade(uint2 screenPos, uint2 resolution, visibility_buffer_data vb)
{
#ifdef OUT_MESHLET
    return float4(debug_color_map(vb.meshletId), 1.0f);
#else
    const mesh_handle mesh = get_instance_data(vb.instanceTableId, MeshHandles, vb.instanceId);
    const transform xform = get_instance_data(vb.instanceTableId, TransformBuffer, vb.instanceId);
    const gpu_material material = get_instance_data(vb.instanceTableId, Materials, vb.instanceId);

    geo_triangle triangleWS;
    float2 triangleUV0[3];
    float3 triangleNormal[3];
    float3 triangleTangent[3];
    float3 triangleBitangent[3];

    const mesh_table meshTable = mesh_table_fetch(mesh);
    const uint3 vertexIndices = mesh_get_meshlet_indices(meshTable, mesh, vb.meshletId, vb.meshletTriangleId);

    [unroll]
    for (uint i = 0u; i < 3u; ++i)
    {
        const uint vertexId = vertexIndices[i];
        const float3 vertexPosition = mesh_get_position(meshTable, vertexId);
        triangleWS.v[i] = mul(xform.localToWorld, float4(vertexPosition, 1.0f)).xyz;
        triangleNormal[i] = mesh_get_normal(meshTable, vertexId);
        triangleTangent[i] = mesh_get_tangent(meshTable, vertexId);
        triangleBitangent[i] = mesh_get_bitangent(meshTable, vertexId);
        triangleUV0[i] = mesh_get_uv0(meshTable, vertexId);
    }

    barycentric_coords bc;
    barycentric_coords bcDDX;
    barycentric_coords bcDDY;
    float3 positionWS;

    if (!visibility_calculate_position_and_barycentric_coords(
            screenPos, resolution, b_CameraBuffer, triangleWS, positionWS, bc, bcDDX, bcDDY))
    {
        return float4(0.0f);
    }

    const float2 uv0 = barycentric_interpolate(bc, triangleUV0);

#if defined(OUT_UV0)
    return float4(uv0, 0.0f, 1.0f);
#endif

    float2 uv0DDX;
    float2 uv0DDY;
    barycentric_partial_derivatives(bcDDX, bcDDY, uv0, triangleUV0, uv0DDX, uv0DDY);

#if defined(OUT_NORMAL_MAP)
    float3 normalWS;

    if (material.normalMapTexture != 0u)
    {
        const float4 sampledNormal = normal_map_sample_grad(material.normalMapTexture, uv0, uv0DDX, uv0DDY);
        const float3 T = normalize(barycentric_interpolate(bc, triangleTangent));
        const float3 B = normalize(barycentric_interpolate(bc, triangleBitangent));
        const float3 N = normalize(barycentric_interpolate(bc, triangleNormal));
        normalWS = normal_map_apply(sampledNormal, T, B, N, (float3x3)xform.normalMatrix);
    }
    else
    {
        const float3 N = barycentric_interpolate(bc, triangleNormal);
        normalWS = normalize(mul((float3x3)xform.normalMatrix, N));
    }

    return float4(normalWS * 0.5f + 0.5f, 1.0f);
#elif defined(OUT_NORMALS)
    const float3 N = barycentric_interpolate(bc, triangleNormal);
    const float3 normalWS = normalize(mul((float3x3)xform.normalMatrix, N));
    return float4(normalWS * 0.5f + 0.5f, 1.0f);
#elif defined(OUT_TANGENTS)
    const float3 T = normalize(barycentric_interpolate(bc, triangleTangent));
    const float3 tangentWS = normalize(mul((float3x3)xform.normalMatrix, T));
    return float4(tangentWS * 0.5f + 0.5f, 1.0f);
#elif defined(OUT_BITANGENTS)
    const float3 B = normalize(barycentric_interpolate(bc, triangleBitangent));
    const float3 bitangentWS = normalize(mul((float3x3)xform.normalMatrix, B));
    return float4(bitangentWS * 0.5f + 0.5f, 1.0f);
#elif defined(OUT_ALBEDO) || defined(OUT_GI_SURFELS)
    float3 outAlbedo = material.albedo;

    if (material.albedoTexture != 0u)
    {
        outAlbedo *= texture_sample_2d_grad(material.albedoTexture, OBLO_SAMPLER_LINEAR_REPEAT, uv0, uv0DDX, uv0DDY).xyz;
    }

    return float4(outAlbedo, 1.0f);
#elif defined(OUT_ROUGHNESS) || defined(OUT_METALNESS)
    float metalness = material.metalness;
    float roughness = material.roughness;

    if (material.metalnessRoughnessTexture != 0u)
    {
        const float4 mr =
            texture_sample_2d_grad(material.metalnessRoughnessTexture, OBLO_SAMPLER_LINEAR_REPEAT, uv0, uv0DDX, uv0DDY);
        metalness *= mr.x;
        roughness *= mr.y;
    }

    #if defined(OUT_ROUGHNESS)
    return float4(float3(roughness), 1.0f);
    #else
    return float4(float3(metalness), 1.0f);
    #endif
#elif defined(OUT_EMISSIVE)
    float3 emitted = material.emissive;

    if (material.emissiveTexture != 0u)
    {
        emitted *= texture_sample_2d_grad(material.emissiveTexture, OBLO_SAMPLER_LINEAR_REPEAT, uv0, uv0DDX, uv0DDY).xyz;
    }

    return float4(emitted / (emitted + 1.0f), 1.0f);
#else
    return float4(0.0f, 0.0f, 0.0f, 1.0f);
#endif
#endif
}

[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 groupId : SV_GroupID, uint groupIndex : SV_GroupIndex)
{
    const uint2 localGroupId = quad_remap_lane_8x8(groupIndex);
    const uint2 screenPos = groupId.xy * 8u + localGroupId;

    uint2 resolution;
    t_InVisibilityBuffer.GetDimensions(resolution.x, resolution.y);

    if (screenPos.x >= resolution.x || screenPos.y >= resolution.y)
    {
        return;
    }

    const uint2 visBufferData = t_InVisibilityBuffer[screenPos];
    visibility_buffer_data vb;

    float4 color;

    if (!visibility_buffer_parse(visBufferData, vb))
    {
        color = float4(0.0f, 0.0f, 0.0f, 1.0f);
    }
    else
    {
        color = visibility_shade(screenPos, resolution, vb);
    }

    t_OutShadedImage[screenPos] = color;
}
