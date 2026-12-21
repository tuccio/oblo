module mesh_attributes;

import renderer.meshes.mesh_defines;
import renderer.meshes.mesh_table;

// Tightly packed 3 floats matching GLSL buffer_reference vec3_attribute (no std430 vec3 padding)
struct vec3_attribute
{
    float x;
    float y;
    float z;
};

public float2 mesh_get_vec2_attribute(mesh_table t, uint attributeId, uint vertexId)
{
    const uint64_t address = t.vertexDataAddress + t.attributeOffsets[attributeId];
    return ((float2*)address)[vertexId];
}

public float3 mesh_get_vec3_attribute(mesh_table t, uint attributeId, uint vertexId)
{
    const uint64_t address = t.vertexDataAddress + t.attributeOffsets[attributeId];
    const vec3_attribute a = ((vec3_attribute*)address)[vertexId];
    return float3(a.x, a.y, a.z);
}

public float4 mesh_get_vec4_attribute(mesh_table t, uint attributeId, uint vertexId)
{
    const uint64_t address = t.vertexDataAddress + t.attributeOffsets[attributeId];
    return ((float4*)address)[vertexId];
}

public float3 mesh_get_position(mesh_table t, uint vertexId)
{
    return mesh_get_vec3_attribute(t, uint(vertex_attribute.position), vertexId);
}

public float3 mesh_get_normal(mesh_table t, uint vertexId)
{
    return mesh_get_vec3_attribute(t, uint(vertex_attribute.normal), vertexId);
}

public float3 mesh_get_tangent(mesh_table t, uint vertexId)
{
    return mesh_get_vec3_attribute(t, uint(vertex_attribute.tangent), vertexId);
}

public float3 mesh_get_bitangent(mesh_table t, uint vertexId)
{
    return mesh_get_vec3_attribute(t, uint(vertex_attribute.bitangent), vertexId);
}

public float2 mesh_get_uv0(mesh_table t, uint vertexId)
{
    return mesh_get_vec2_attribute(t, uint(vertex_attribute.uv0), vertexId);
}
