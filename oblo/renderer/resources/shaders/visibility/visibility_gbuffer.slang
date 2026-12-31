import deferred.gbuffer;
import renderer.camera;
import renderer.geometry.barycentric;
import renderer.geometry.ray;
import renderer.instances;
import renderer.material;
import renderer.meshes.mesh_attributes;
import renderer.meshes.mesh_defines;
import renderer.meshes.mesh_handle;
import renderer.meshes.mesh_indices;
import renderer.meshes.mesh_table;
import renderer.meshes.skinning;
import renderer.motion_vectors;
import renderer.quad;
import renderer.shading.normal_mapping;
import renderer.shading.pbr;
import renderer.shading.pbr_utility;
import renderer.transform;
import visibility.visibility_buffer;
import visibility.visibility_utils;

[[vk::binding(16, 0)]]
ConstantBuffer<camera_buffer> b_CameraBuffer;
[[vk::binding(11, 0), vk::image_format("rg32ui")]]
RWTexture2D<uint2> t_InVisibilityBuffer;
[[vk::binding(12, 0), vk::image_format("rgba8")]]
RWTexture2D<float4> t_OutGBuffer0;
[[vk::binding(13, 0), vk::image_format("rgb10_a2")]]
RWTexture2D<float4> t_OutGBuffer1;
[[vk::binding(14, 0), vk::image_format("r11f_g11f_b10f")]]
RWTexture2D<float3> t_OutGBuffer2;
#if OUT_MOTION_VECTORS
[[vk::binding(15, 0), vk::image_format("rg16f")]]
RWTexture2D<float2> t_OutMotionVectors;
#endif

void write_empty_pixel(uint2 screenPos)
{
    t_OutGBuffer0[screenPos] = float4(0.0f);
    t_OutGBuffer1[screenPos] = float4(0.0f);
    t_OutGBuffer2[screenPos] = float3(0.0f);
#if OUT_MOTION_VECTORS
    t_OutMotionVectors[screenPos] = motion_vectors_encode(float2(0.0f));
#endif
}

[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 groupId: SV_GroupID, uint groupIndex: SV_GroupIndex)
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

    if (!visibility_buffer_parse(visBufferData, vb))
    {
        write_empty_pixel(screenPos);
        return;
    }

    const mesh_handle mesh = get_instance_data(vb.instanceTableId, MeshHandles, vb.instanceId);
    transform* xform = get_instance_data_ptr(vb.instanceTableId, TransformBuffer, vb.instanceId);
    gpu_material* material = get_instance_data_ptr(vb.instanceTableId, Materials, vb.instanceId);

    const bool hasSkinningInstanceData = has_instance_data(vb.instanceTableId, JointSkinningChunks);

    geo_triangle triangleWS;
#if OUT_MOTION_VECTORS
    float3 trianglePosMS[3];
#endif
    float2 triangleUV0[3];
    float3 triangleNormal[3];

    const mesh_table meshTable = mesh_table_fetch(mesh);
    const uint3 vertexIndices = mesh_get_meshlet_indices(meshTable, mesh, vb.meshletId, vb.meshletTriangleId);

    const bool hasSkinningMeshAttributes = mesh_table_has_attributes(meshTable,
        (1u << uint(vertex_attribute.joint_indices)) | (1u << uint(vertex_attribute.joint_weights)));

    const bool isSkinned = hasSkinningInstanceData && hasSkinningMeshAttributes;
    const uint normalMapTexture = material->normalMapTexture;
    const bool hasNormalMap = normalMapTexture != 0u;

    [unroll]
    for (uint i = 0u; i < 3u; ++i)
    {
        const uint vertexId = vertexIndices[i];
        if (!isSkinned)
        {
            const float3 posMS = mesh_get_position(meshTable, vertexId);
            triangleWS.v[i] = mul(xform->localToWorld, float4(posMS, 1.0f)).xyz;
#if OUT_MOTION_VECTORS
            trianglePosMS[i] = posMS;
#endif
        }
        triangleNormal[i] = mesh_get_normal(meshTable, vertexId);
        triangleUV0[i] = mesh_get_uv0(meshTable, vertexId);
    }

    float3x3 triangleNormalMatrix[3];

    if (isSkinned)
    {

        skinning_joint_chunks* chunks = get_instance_data_ptr(vb.instanceTableId, JointSkinningChunks, vb.instanceId);

        [unroll]
        for (uint i = 0u; i < 3u; ++i)
        {
            const uint vertexId = vertexIndices[i];
            const float3 inPosition = mesh_get_position(meshTable, vertexId);
            const uint4 inJointIndices = mesh_get_joint_indices(meshTable, vertexId);
            const float4 inJointWeights = mesh_get_joint_weights(meshTable, vertexId);
            const float4x4 skinningMatrix = skinning_calculate_weighted_matrix(chunks, inJointIndices, inJointWeights);
            triangleWS.v[i] = mul(skinningMatrix, float4(inPosition, 1.0f)).xyz;
#if OUT_MOTION_VECTORS
            trianglePosMS[i] = triangleWS.v[i];
#endif
            triangleNormalMatrix[i] = (float3x3) skinningMatrix;
            triangleNormal[i] = mul(triangleNormalMatrix[i], triangleNormal[i]);
        }
    }

    barycentric_coords bc;
    barycentric_coords bcDDX;
    barycentric_coords bcDDY;
    float3 positionWS;

    if (!visibility_calculate_position_and_barycentric_coords(screenPos,
            resolution,
            b_CameraBuffer,
            triangleWS,
            positionWS,
            bc,
            bcDDX,
            bcDDY))
    {
        write_empty_pixel(screenPos);
        return;
    }

    const float2 uv0 = barycentric_interpolate(bc, triangleUV0);
    float2 uv0DDX;
    float2 uv0DDY;
    barycentric_partial_derivatives(bcDDX, bcDDY, uv0, triangleUV0, uv0DDX, uv0DDY);

    float3 normalWS;

    const float3x3 identity3x3 = float3x3(1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f);
    const float3x3 normalMatrix = isSkinned ? identity3x3 : (float3x3) xform->normalMatrix;

    if (hasNormalMap)
    {
        float3 triangleTangent[3];
        float3 triangleBitangent[3];

        [unroll]
        for (uint i = 0u; i < 3u; ++i)
        {
            const uint vertexId = vertexIndices[i];
            float3 tangent = mesh_get_tangent(meshTable, vertexId);
            float3 bitangent = mesh_get_bitangent(meshTable, vertexId);

            if (isSkinned)
            {
                tangent = mul(triangleNormalMatrix[i], tangent);
                bitangent = mul(triangleNormalMatrix[i], bitangent);
            }

            triangleTangent[i] = tangent;
            triangleBitangent[i] = bitangent;
        }

        const float4 sampledNormal = normal_map_sample_grad(normalMapTexture, uv0, uv0DDX, uv0DDY);
        const float3 T = normalize(barycentric_interpolate(bc, triangleTangent));
        const float3 B = normalize(barycentric_interpolate(bc, triangleBitangent));
        const float3 N = normalize(barycentric_interpolate(bc, triangleNormal));
        normalWS = normal_map_apply(sampledNormal, T, B, N, normalMatrix);
    }
    else
    {
        const float3 N = barycentric_interpolate(bc, triangleNormal);
        normalWS = normalize(mul(normalMatrix, N));
    }

    const pbr_gbuffer_parameters pbr = pbr_extract_gbuffer_parameters(material, uv0, uv0DDX, uv0DDY);

    gbuffer0 g0;
    g0.albedo = pbr.albedo;
    g0.metalness = pbr.metalness;

    gbuffer1 g1;
    g1.normal = normalWS;
    g1.roughness = pbr.roughness;

    gbuffer2 g2;
    g2.emissive = pbr.emissive;

    t_OutGBuffer0[screenPos] = gbuffer_pack(g0);
    t_OutGBuffer1[screenPos] = gbuffer_pack(g1);
    t_OutGBuffer2[screenPos] = gbuffer_pack(g2);

#if OUT_MOTION_VECTORS
    const float3 prevPos = barycentric_interpolate(bc, trianglePosMS);
    const float3 prevPositionWS = isSkinned ? prevPos : mul(xform->lastFrameLocalToWorld, float4(prevPos, 1.0f)).xyz;
    const float2 curNDC = visibility_calculate_position_ndc_2d(b_CameraBuffer.viewProjection, positionWS);
    const float2 prevNDC = visibility_calculate_position_ndc_2d(b_CameraBuffer.lastFrameViewProjection, prevPositionWS);
    t_OutMotionVectors[screenPos] = motion_vectors_encode(curNDC - prevNDC);
#endif
}
