import renderer.camera;
import renderer.config;
import renderer.instances;
import renderer.material;
import renderer.math;
import renderer.meshes.mesh_attributes;
import renderer.meshes.mesh_data;
import renderer.meshes.mesh_defines;
import renderer.meshes.mesh_handle;
import renderer.meshes.mesh_indices;
import renderer.meshes.mesh_table;
import renderer.meshes.skinning;
import renderer.transform;
import renderer.utility.compute_utility;
import visibility.visibility_buffer;

[[vk::binding(0, 0)]]
ConstantBuffer<camera_buffer> b_CameraBuffer;
[[vk::binding(1, 0)]]
StructuredBuffer<uint> b_PreCullingIdMap;

struct push_constants
{
    uint instanceTableId;
};

[[vk::push_constant]]
push_constants c_PushConstants;

struct mesh_vertex
{
    float4 position : SV_Position;
#ifdef OBLO_ALPHA_MASK
    [[vk::location(0)]] float2 uv0 : TEXCOORD0;
#endif
};

struct mesh_primitive
{
    nointerpolation[[vk::location(0)]] uint2 visibilityBufferData;
#ifdef OBLO_ALPHA_MASK
    nointerpolation[[vk::location(1)]] uint albedoTexture;
    nointerpolation[[vk::location(2)]] float alphaCutoff;
#endif
};

[shader("mesh")]
[outputtopology("triangle")]
[numthreads(oblo.subgroup_size, 1, 1)]
void main(uint3 dispatchThreadId: SV_DispatchThreadID,
          uint drawId: SV_DrawIndex,
          out vertices mesh_vertex outVertices[OBLO_MESHLET_MAX_VERTICES],
          out indices uint3 outTriangles[OBLO_MESHLET_MAX_PRIMITIVES],
          out primitives mesh_primitive outPrimitives[OBLO_MESHLET_MAX_PRIMITIVES])
{
    const uint3 numWorkGroups = get_num_workgroups();
    const uint preCullingId = b_PreCullingIdMap[drawId];
    const uint meshletId = dispatchThreadId.y;

    const mesh_handle meshHandle = get_instance_data(c_PushConstants.instanceTableId, MeshHandles, preCullingId);
    const mesh_table table = mesh_table_fetch(meshHandle);

    const uint meshIndex = mesh_handle_as_index(meshHandle);
    const mesh_draw_range meshRange = mesh_get_draw_range(table, meshIndex);

    const uint globalMeshletId = meshRange.meshletOffset + meshletId;
    const meshlet_draw_range meshletRange = mesh_get_meshlet_draw_range(table, globalMeshletId);

    const uint meshletTriangleCount = meshletRange.indexCount / 3u;

    SetMeshOutputCounts(meshletRange.vertexCount, meshletTriangleCount);

    if (meshletRange.vertexCount == 0u || meshletRange.indexCount == 0u)
    {
        return;
    }

    const uint meshletThreadsCount = numWorkGroups.x * oblo.subgroup_size;

    const uint maxVerticesPerThread = round_up_div(meshletRange.vertexCount, meshletThreadsCount);
    const uint meshletVertexBegin = dispatchThreadId.x * maxVerticesPerThread;
    const uint meshletVertexEnd = min(meshletVertexBegin + maxVerticesPerThread, meshletRange.vertexCount);

    const uint baseVertex = meshRange.vertexOffset + meshletRange.vertexOffset;

    const bool hasSkinningInstanceData = has_instance_data(c_PushConstants.instanceTableId, JointSkinningChunks);

    const bool hasSkinningMeshAttributes = mesh_table_has_attributes(table,
                                                                     (1u << uint(vertex_attribute.joint_indices)) |
                                                                         (1u << uint(vertex_attribute.joint_weights)));

    const bool performSkinning = hasSkinningInstanceData && hasSkinningMeshAttributes;

#ifdef OBLO_ALPHA_MASK
    uint albedoTexture = 0u;
    float alphaCutoff = 0.0f;
    bool sampleAlphaMask = false;

    if (has_instance_data(c_PushConstants.instanceTableId, Materials) &&
        mesh_table_has_attributes(table, 1u << uint(vertex_attribute.uv0)))
    {
        const gpu_material material = get_instance_data(c_PushConstants.instanceTableId, Materials, preCullingId);
        if (material.alphaCutoff > 0.0f && material.albedoTexture != 0u)
        {
            albedoTexture = material.albedoTexture;
            alphaCutoff = material.alphaCutoff;
            sampleAlphaMask = true;
        }
    }
#endif

    if (performSkinning)
    {
        skinning_joint_chunks* chunks =
            get_instance_data_ptr(c_PushConstants.instanceTableId, JointSkinningChunks, preCullingId);

        for (uint meshletVertexId = meshletVertexBegin; meshletVertexId < meshletVertexEnd; ++meshletVertexId)
        {
            const uint meshVertexId = baseVertex + meshletVertexId;
            const float3 inPosition = mesh_get_position(table, meshVertexId);

            const uint4 inJointIndices = mesh_get_joint_indices(table, meshVertexId);
            const float4 inJointWeights = mesh_get_joint_weights(table, meshVertexId);

            const float4x4 skinningMatrix = skinning_calculate_weighted_matrix(chunks, inJointIndices, inJointWeights);

            const float4 positionWS = mul(skinningMatrix, float4(inPosition, 1.0f));
            const float4 positionNDC = mul(b_CameraBuffer.viewProjection, positionWS);

            outVertices[meshletVertexId].position = positionNDC;
#ifdef OBLO_ALPHA_MASK
            outVertices[meshletVertexId].uv0 = sampleAlphaMask ? mesh_get_uv0(table, meshVertexId) : float2(0.0f);
#endif
        }
    }
    else
    {
        const transform instanceTransform =
            get_instance_data(c_PushConstants.instanceTableId, TransformBuffer, preCullingId);

        const float4x4 localToWorld = instanceTransform.localToWorld;

        for (uint meshletVertexId = meshletVertexBegin; meshletVertexId < meshletVertexEnd; ++meshletVertexId)
        {
            const uint meshVertexId = baseVertex + meshletVertexId;
            const float3 inPosition = mesh_get_position(table, meshVertexId);

            const float4 positionWS = mul(localToWorld, float4(inPosition, 1.0f));
            const float4 positionNDC = mul(b_CameraBuffer.viewProjection, positionWS);

            outVertices[meshletVertexId].position = positionNDC;
#ifdef OBLO_ALPHA_MASK
            outVertices[meshletVertexId].uv0 = sampleAlphaMask ? mesh_get_uv0(table, meshVertexId) : float2(0.0f);
#endif
        }
    }

    const uint maxTrianglesPerThread = round_up_div(meshletTriangleCount, meshletThreadsCount);
    const uint meshletTriangleBegin = dispatchThreadId.x * maxTrianglesPerThread;
    const uint meshletTriangleEnd = min(meshletTriangleBegin + maxTrianglesPerThread, meshletTriangleCount);

    for (uint meshletTriangleId = meshletTriangleBegin; meshletTriangleId < meshletTriangleEnd; ++meshletTriangleId)
    {
        const uint3 triangleIndices =
            meshlet_get_triangle_microindices(table, meshRange, meshletRange, meshletTriangleId);

        outTriangles[meshletTriangleId] = triangleIndices;

        visibility_buffer_data vb;
        vb.instanceTableId = c_PushConstants.instanceTableId;
        vb.instanceId = preCullingId;
        vb.meshletId = globalMeshletId;
        vb.meshletTriangleId = meshletTriangleId;

        outPrimitives[meshletTriangleId].visibilityBufferData = visibility_buffer_pack(vb);
#ifdef OBLO_ALPHA_MASK
        outPrimitives[meshletTriangleId].albedoTexture = albedoTexture;
        outPrimitives[meshletTriangleId].alphaCutoff = alphaCutoff;
#endif
    }
}
