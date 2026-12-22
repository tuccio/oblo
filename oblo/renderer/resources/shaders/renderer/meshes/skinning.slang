module skinning;

import oblo_gen;
import ecs.entity;
import ecs.entity_set;
import renderer.instance_id;
import renderer.instances;
import renderer.meshes.mesh_attributes;
import renderer.meshes.mesh_defines;
import renderer.meshes.mesh_table;

public uint4 mesh_get_u16vec4_attribute_as_uvec4(mesh_table t, uint attributeId, uint vertexId)
{
    const uint64_t address = t.vertexDataAddress + t.attributeOffsets[attributeId];
    const vector<uint16_t, 4> r = ((vector<uint16_t, 4>*) address)[vertexId];
    return uint4(uint(r.x), uint(r.y), uint(r.z), uint(r.w));
}

public uint4 mesh_get_joint_indices(mesh_table t, uint vertexId)
{
    return mesh_get_u16vec4_attribute_as_uvec4(t, uint(vertex_attribute.joint_indices), vertexId);
}

public float4 mesh_get_joint_weights(mesh_table t, uint vertexId)
{
    return mesh_get_vec4_attribute(t, uint(vertex_attribute.joint_weights), vertexId);
}

public static const uint g_skinningMaxChunks = 31u;
public static const uint g_skinningJointsPerChunk = 16u;

public struct skinning_joint_chunks
{
    public ecs_entity chunks[g_skinningMaxChunks];
    public uint numJoints;
};

public struct skinning_joint_transform
{
    public float4x4 jointMatrices[g_skinningJointsPerChunk];
};

public static const instance_slot<skinning_joint_chunks> JointSkinningChunks = { oblo.gen.i_JointSkinningChunksBuffer };
public static const instance_slot<skinning_joint_transform> JointSkinningTransforms = {
    oblo.gen.i_JointSkinningTransformBuffer
};

void skinning_split_chunk_index(uint jointIndex, out uint chunkIndex, out uint localJointIndex)
{
    chunkIndex = jointIndex / g_skinningJointsPerChunk;
    localJointIndex = jointIndex % g_skinningJointsPerChunk;
}

public float4x4 skinning_fetch_matrix(skinning_joint_chunks* chunks, uint jointIndex)
{
    uint chunkIndex;
    uint localJointIndex;
    skinning_split_chunk_index(jointIndex, chunkIndex, localJointIndex);

    float4x4 result = float4x4(0.0f);

    if (chunkIndex < g_skinningMaxChunks && localJointIndex < g_skinningJointsPerChunk)
    {
        const ecs_entity jointChunk = chunks->chunks[chunkIndex];

        if (ecs_entity_is_valid(jointChunk))
        {
            ecs_entity_set_entry entityInfo;

            if (ecs_entity_set_try_find(jointChunk, entityInfo))
            {
                uint instanceTableId;
                uint instanceId;
                instance_parse_global_id(entityInfo.globalInstanceId, instanceTableId, instanceId);

                skinning_joint_transform* xform =
                    get_instance_data_ptr(instanceTableId, JointSkinningTransforms, instanceId);

                result = xform->jointMatrices[localJointIndex];
            }
        }
    }

    return result;
}

public float4x4 skinning_calculate_weighted_matrix(skinning_joint_chunks* chunks,
                                                   uint4 jointIndices,
                                                   float4 jointWeights)
{
    return jointWeights[0] * skinning_fetch_matrix(chunks, jointIndices[0]) +
        jointWeights[1] * skinning_fetch_matrix(chunks, jointIndices[1]) +
        jointWeights[2] * skinning_fetch_matrix(chunks, jointIndices[2]) +
        jointWeights[3] * skinning_fetch_matrix(chunks, jointIndices[3]);
}
