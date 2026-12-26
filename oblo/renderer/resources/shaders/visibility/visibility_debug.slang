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

[[vk::binding(16, 0)]]
ConstantBuffer<camera_buffer> b_CameraBuffer;
[[vk::binding(11, 0), vk::image_format("rg32ui")]]
RWTexture2D<uint2> t_InVisibilityBuffer;
[[vk::binding(12, 0), vk::image_format("rgba8")]]
RWTexture2D<float4> t_OutShadedImage;

enum visibility_debug_mode : uint
{
    albedo,
    normal_map,
    normals,
    tangents,
    bitangents,
    uv0,
    meshlet,
    metalness,
    roughness,
    emissive,
};

float4 visibility_shade<let Mode : visibility_debug_mode>(uint2 screenPos, uint2 resolution, visibility_buffer_data vb)
{
    if (Mode == visibility_debug_mode.meshlet)
    {
        return float4(debug_color_map(vb.meshletId), 1.0f);
    }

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

    if (!visibility_calculate_position_and_barycentric_coords(screenPos,
            resolution,
            b_CameraBuffer,
            triangleWS,
            positionWS,
            bc,
            bcDDX,
            bcDDY))
    {
        return float4(0.0f);
    }

    const float2 uv0 = barycentric_interpolate(bc, triangleUV0);

    if (Mode == visibility_debug_mode.uv0)
    {
        return float4(uv0, 0.0f, 1.0f);
    }

    float2 uv0DDX;
    float2 uv0DDY;
    barycentric_partial_derivatives(bcDDX, bcDDY, uv0, triangleUV0, uv0DDX, uv0DDY);

    if (Mode == visibility_debug_mode.normal_map)
    {
        float3 normalWS;

        if (material.normalMapTexture != 0u)
        {
            const float4 sampledNormal = normal_map_sample_grad(material.normalMapTexture, uv0, uv0DDX, uv0DDY);
            const float3 T = normalize(barycentric_interpolate(bc, triangleTangent));
            const float3 B = normalize(barycentric_interpolate(bc, triangleBitangent));
            const float3 N = normalize(barycentric_interpolate(bc, triangleNormal));
            normalWS = normal_map_apply(sampledNormal, T, B, N, (float3x3) xform.normalMatrix);
        }
        else
        {
            const float3 N = barycentric_interpolate(bc, triangleNormal);
            normalWS = normalize(mul((float3x3) xform.normalMatrix, N));
        }

        return float4(normalWS * 0.5f + 0.5f, 1.0f);
    }
    else if (Mode == visibility_debug_mode.normals)
    {
        const float3 N = barycentric_interpolate(bc, triangleNormal);
        const float3 normalWS = normalize(mul((float3x3) xform.normalMatrix, N));
        return float4(normalWS * 0.5f + 0.5f, 1.0f);
    }
    else if (Mode == visibility_debug_mode.tangents)
    {
        const float3 T = normalize(barycentric_interpolate(bc, triangleTangent));
        const float3 tangentWS = normalize(mul((float3x3) xform.normalMatrix, T));
        return float4(tangentWS * 0.5f + 0.5f, 1.0f);
    }
    else if (Mode == visibility_debug_mode.bitangents)
    {
        const float3 B = normalize(barycentric_interpolate(bc, triangleBitangent));
        const float3 bitangentWS = normalize(mul((float3x3) xform.normalMatrix, B));
        return float4(bitangentWS * 0.5f + 0.5f, 1.0f);
    }
    else if (Mode == visibility_debug_mode.albedo)
    {
        float3 outAlbedo = material.albedo;

        if (material.albedoTexture != 0u)
        {
            outAlbedo *= texture_sample_2d_grad(material.albedoTexture, sampler_id.user, uv0, uv0DDX, uv0DDY).xyz;
        }

        return float4(outAlbedo, 1.0f);
    }
    else if (Mode == visibility_debug_mode.roughness || Mode == visibility_debug_mode.metalness)
    {
        float metalness = material.metalness;
        float roughness = material.roughness;

        if (material.metalnessRoughnessTexture != 0u)
        {
            const float4 mr = texture_sample_2d_grad(material.metalnessRoughnessTexture,
                sampler_id.linear_repeat,
                uv0,
                uv0DDX,
                uv0DDY);
            metalness *= mr.x;
            roughness *= mr.y;
        }

        return Mode == visibility_debug_mode.roughness ? float4(float3(roughness), 1.0f)
                                                       : float4(float3(metalness), 1.0f);
    }
    else if (Mode == visibility_debug_mode.emissive)
    {
        float3 emitted = material.emissive;

        if (material.emissiveTexture != 0u)
        {
            emitted *=
                texture_sample_2d_grad(material.emissiveTexture, sampler_id.linear_repeat, uv0, uv0DDX, uv0DDY).xyz;
        }

        return float4(emitted / (emitted + 1.0f), 1.0f);
    }

    return float4(0.0f, 0.0f, 0.0f, 1.0f);
}

void visibility_debug_dispatch<let Mode : visibility_debug_mode>(uint3 groupId, uint groupIndex)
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
        color = visibility_shade<Mode>(screenPos, resolution, vb);
    }

    t_OutShadedImage[screenPos] = color;
}

[shader("compute")]
[numthreads(8, 8, 1)]
void out_albedo(uint3 g: SV_GroupID, uint i: SV_GroupIndex)
{
    visibility_debug_dispatch<visibility_debug_mode.albedo>(g, i);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void out_normal_map(uint3 g: SV_GroupID, uint i: SV_GroupIndex)
{
    visibility_debug_dispatch<visibility_debug_mode.normal_map>(g, i);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void out_normals(uint3 g: SV_GroupID, uint i: SV_GroupIndex)
{
    visibility_debug_dispatch<visibility_debug_mode.normals>(g, i);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void out_tangents(uint3 g: SV_GroupID, uint i: SV_GroupIndex)
{
    visibility_debug_dispatch<visibility_debug_mode.tangents>(g, i);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void out_bitangents(uint3 g: SV_GroupID, uint i: SV_GroupIndex)
{
    visibility_debug_dispatch<visibility_debug_mode.bitangents>(g, i);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void out_uv0(uint3 g: SV_GroupID, uint i: SV_GroupIndex)
{
    visibility_debug_dispatch<visibility_debug_mode.uv0>(g, i);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void out_meshlet(uint3 g: SV_GroupID, uint i: SV_GroupIndex)
{
    visibility_debug_dispatch<visibility_debug_mode.meshlet>(g, i);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void out_metalness(uint3 g: SV_GroupID, uint i: SV_GroupIndex)
{
    visibility_debug_dispatch<visibility_debug_mode.metalness>(g, i);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void out_roughness(uint3 g: SV_GroupID, uint i: SV_GroupIndex)
{
    visibility_debug_dispatch<visibility_debug_mode.roughness>(g, i);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void out_emissive(uint3 g: SV_GroupID, uint i: SV_GroupIndex)
{
    visibility_debug_dispatch<visibility_debug_mode.emissive>(g, i);
}
