module alpha_mask;

import renderer.geometry.barycentric;
import renderer.instance_id;
import renderer.instances;
import renderer.material;
import renderer.meshes.mesh_attributes;
import renderer.meshes.mesh_defines;
import renderer.meshes.mesh_handle;
import renderer.meshes.mesh_indices_rt;
import renderer.meshes.mesh_table;
import renderer.textures;

public bool alpha_mask_accept_hit(uint rtInstanceId, uint primitiveIndex, float2 barycentrics, float lod = 0.0f)
{
    uint instanceTableId;
    uint instanceId;
    instance_parse_global_id(rtInstanceId, instanceTableId, instanceId);

    if (!has_instance_data(instanceTableId, Materials))
    {
        return true;
    }

    gpu_material* material = get_instance_data_ptr(instanceTableId, Materials, instanceId);

    const float alphaCutoff = material->alphaCutoff;
    const uint albedoTexture = material->albedoTexture;

    if (alphaCutoff <= 0.0f || albedoTexture == 0u)
    {
        return true;
    }

    const mesh_handle mesh = get_instance_data(instanceTableId, MeshHandles, instanceId);
    const mesh_table meshTable = mesh_table_fetch(mesh);

    if (!mesh_table_has_attributes(meshTable, 1u << uint(vertex_attribute.uv0)))
    {
        return true;
    }

    const uint3 vertexIndices = mesh_get_primitive_indices(meshTable, mesh, primitiveIndex);

    float2 triangleUV0[3];

    [unroll]
    for (uint i = 0u; i < 3u; ++i)
    {
        triangleUV0[i] = mesh_get_uv0(meshTable, vertexIndices[i]);
    }

    barycentric_coords bc;
    bc.lambda = float3(1.0f - barycentrics.x - barycentrics.y, barycentrics.x, barycentrics.y);

    const float2 uv0 = barycentric_interpolate(bc, triangleUV0);
    const float alpha = texture_sample_2d_lod(albedoTexture, sampler_id.linear_repeat, uv0, lod).a;

    return alpha >= alphaCutoff;
}
