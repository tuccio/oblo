import pathtracing.pathtracing;
import pathtracing.pathtracing_shading;
import renderer.camera;
import renderer.geometry.ray_cone;
import renderer.lights;
import renderer.nrd.nrd;
import renderer.random.random;
#if USE_VISIBILITY_BUFFER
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
import renderer.shading.normal_mapping;
import renderer.shading.pbr;
import renderer.shading.pbr_utility;
import renderer.textures;
import renderer.transform;
import skybox.skybox_utility;
import visibility.visibility_buffer;
import visibility.visibility_utils;

struct skybox_settings
{
    float3 g_SkyboxMultiplier;
    uint g_SkyboxTexture;
};

[[vk::binding(0, 0)]]
ConstantBuffer<light_config> b_LightConfig;
[[vk::binding(1, 0)]]
StructuredBuffer<light_data> b_LightData;
[[vk::binding(3, 0)]]
ConstantBuffer<skybox_settings> b_SkyboxSettings;
[[vk::binding(26, 0)]]
[[vk::image_format("rg32ui")]]
RWTexture2D<uint2> t_InVisibilityBuffer;
#endif

[[vk::binding(11, 0)]]
RaytracingAccelerationStructure u_SceneTLAS;
[[vk::binding(16, 0)]]
ConstantBuffer<camera_buffer> b_CameraBuffer;

[[vk::binding(27, 0)]]
[[vk::image_format("rgba16f")]]
RWTexture2D<float4> t_OutDiffRadianceHitDist;
[[vk::binding(21, 0)]]
[[vk::image_format("rgba16f")]]
RWTexture2D<float4> t_OutAlbedo;
[[vk::binding(22, 0)]]
[[vk::image_format("rgba16f")]]
RWTexture2D<float4> t_OutEmissive;
[[vk::binding(23, 0)]]
[[vk::image_format("r32f")]]
RWTexture2D<float> t_OutViewZ;
[[vk::binding(24, 0)]]
[[vk::image_format("rgb10_a2")]]
RWTexture2D<float4> t_OutNormalRoughness;
[[vk::binding(25, 0)]]
[[vk::image_format("rgba16f")]]
RWTexture2D<float4> t_OutSpecRadianceHitDist;

struct push_constants
{
    uint randomSeed;
};

[[vk::push_constant]]
push_constants c_PushConstants;

static const uint g_SamplesPerPixel = 1u;
static const uint g_MaxBounces = 8u;
static const float g_HitDistNormRange = 10.0f;
static const float3 g_HitDistParams = float3(10.0f, 0.0f, 1.0f);

#if USE_VISIBILITY_BUFFER
void write_sky_pixel(uint2 launchId, float3 primaryDir)
{
    const float2 uv = skybox_uv_from_ray_direction(primaryDir);
    const float3 skyRadiance =
        texture_sample_2d_lod(b_SkyboxSettings.g_SkyboxTexture, sampler_id.linear_repeat, uv, 0.0f).xyz *
        b_SkyboxSettings.g_SkyboxMultiplier;

    t_OutAlbedo[launchId] = float4(0.0f);
    t_OutEmissive[launchId] = float4(skyRadiance, 1.0f);
    t_OutDiffRadianceHitDist[launchId] = nrd_reblur_pack_radiance_and_norm_hit_dist(float3(0.0f), 0.0f, true);
    t_OutSpecRadianceHitDist[launchId] = nrd_reblur_pack_radiance_and_norm_hit_dist(float3(0.0f), 0.0f, true);
    t_OutViewZ[launchId] = -NRD_FP16_MAX_VALUE;
    t_OutNormalRoughness[launchId] = float4(0.0f);
}
#endif

[shader("raygeneration")]
void main()
{
    const uint2 launchId = DispatchRaysIndex().xy;
    const uint2 launchSize = DispatchRaysDimensions().xy;
    const float2 positionNDC = screen_to_ndc(launchId, launchSize);
    const float3 primaryDir = camera_ray_direction(b_CameraBuffer, positionNDC);

#if USE_VISIBILITY_BUFFER
    const uint2 visBufferData = t_InVisibilityBuffer[launchId];
    visibility_buffer_data vb;
    if (!visibility_buffer_parse(visBufferData, vb))
    {
        write_sky_pixel(launchId, primaryDir);
        return;
    }

    const mesh_handle mesh = get_instance_data(vb.instanceTableId, MeshHandles, vb.instanceId);
    const transform xform = get_instance_data(vb.instanceTableId, TransformBuffer, vb.instanceId);
    const gpu_material material = get_instance_data(vb.instanceTableId, Materials, vb.instanceId);

    const bool hasSkinningInstanceData = has_instance_data(vb.instanceTableId, JointSkinningChunks);

    geo_triangle triangleWS;
    float2 triangleUV0[3];
    float3 triangleNormal[3];

    const mesh_table meshTable = mesh_table_fetch(mesh);
    const uint3 vertexIndices = mesh_get_meshlet_indices(meshTable, mesh, vb.meshletId, vb.meshletTriangleId);

    const bool hasSkinningMeshAttributes = mesh_table_has_attributes(meshTable,
        (1u << uint(vertex_attribute.joint_indices)) | (1u << uint(vertex_attribute.joint_weights)));

    const bool isSkinned = hasSkinningInstanceData && hasSkinningMeshAttributes;

    [unroll]
    for (uint i = 0u; i < 3u; ++i)
    {
        const uint vertexId = vertexIndices[i];
        if (!isSkinned)
        {
            const float3 vertexPosition = mesh_get_position(meshTable, vertexId);
            triangleWS.v[i] = mul(xform.localToWorld, float4(vertexPosition, 1.0f)).xyz;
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
            triangleNormalMatrix[i] = (float3x3) skinningMatrix;
            triangleNormal[i] = mul(triangleNormalMatrix[i], triangleNormal[i]);
        }
    }

    barycentric_coords bc;
    barycentric_coords bcDDX;
    barycentric_coords bcDDY;
    float3 primaryPosWS;

    if (!visibility_calculate_position_and_barycentric_coords(launchId,
            launchSize,
            b_CameraBuffer,
            triangleWS,
            primaryPosWS,
            bc,
            bcDDX,
            bcDDY))
    {
        write_sky_pixel(launchId, primaryDir);
        return;
    }

    const float2 uv0 = barycentric_interpolate(bc, triangleUV0);
    float2 uv0DDX;
    float2 uv0DDY;
    barycentric_partial_derivatives(bcDDX, bcDDY, uv0, triangleUV0, uv0DDX, uv0DDY);

    const float3x3 identity3x3 = float3x3(1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f);
    const float3x3 normalMatrix = isSkinned ? identity3x3 : (float3x3) xform.normalMatrix;

    float3 primaryNormWS;
    if (material.normalMapTexture != 0u)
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

        const float4 sampledNormal = normal_map_sample_grad(material.normalMapTexture, uv0, uv0DDX, uv0DDY);
        const float3 T = normalize(barycentric_interpolate(bc, triangleTangent));
        const float3 B = normalize(barycentric_interpolate(bc, triangleBitangent));
        const float3 N = normalize(barycentric_interpolate(bc, triangleNormal));
        primaryNormWS = normal_map_apply(sampledNormal, T, B, N, normalMatrix);
    }
    else
    {
        primaryNormWS = normalize(mul(normalMatrix, barycentric_interpolate(bc, triangleNormal)));
    }

    const pbr_material primaryPbr = pbr_extract_parameters(material, uv0, uv0DDX, uv0DDY);
    const float primaryHitT = length(primaryPosWS - b_CameraBuffer.position);
    const ray_cone primaryCone = ray_cone_propagate(ray_cone_primary(b_CameraBuffer, launchSize), primaryHitT);
#endif

    pathtracing_payload payload;
    payload.seed = random_seed(c_PushConstants.randomSeed, launchId.x + launchId.y * launchSize.x);

    float3 accumulatedDiffRadiance = float3(0.0f);
    float3 accumulatedSpecRadiance = float3(0.0f);
    float3 primaryAlbedo = float3(0.0f);
    float3 primaryEmissive = float3(0.0f);
    float3 primaryPositionWS = float3(0.0f);
    float3 primaryNormalWS = float3(0.0f);
    float primaryRoughness = 1.0f;
    bool primaryHit = false;
    float accumulatedDiffHitDist = 0.0f;
    float accumulatedSpecHitDist = 0.0f;

    for (uint sampleIdx = 0u; sampleIdx < g_SamplesPerPixel; ++sampleIdx)
    {
        payload.diffRadiance = float3(0.0f);
        payload.specRadiance = float3(0.0f);
        payload.throughput = float3(1.0f);
        payload.primaryAlbedo = float3(0.0f);
        payload.primaryEmissive = float3(0.0f);
        payload.primaryPositionWS = float3(0.0f);
        payload.primaryNormalWS = float3(0.0f);
        payload.primaryRoughness = 1.0f;
        payload.primaryHit = false;
        payload.primaryIsSpecular = false;
        payload.diffHitDistance = g_HitDistNormRange;
        payload.specHitDistance = g_HitDistNormRange;
        payload.opaqueBounces = 0u;
        payload.done = false;

#if USE_VISIBILITY_BUFFER
        payload.depth = 0u;
        // Shade primary hit directly from the rasterized visibility buffer (no primary TraceRay).
        pathtracing_shade_hit(payload,
            primaryPosWS,
            primaryNormWS,
            primaryDir,
            primaryCone,
            primaryPbr,
            primaryHitT,
            u_SceneTLAS,
            b_LightConfig,
            b_LightData,
            2u);
        const uint startDepth = 1u;
#else
        const ray_cone primaryCone = ray_cone_primary(b_CameraBuffer, launchSize);
        payload.origin = b_CameraBuffer.position;
        payload.direction = primaryDir;
        payload.coneWidth = primaryCone.width;
        payload.coneSpreadAngle = primaryCone.spreadAngle;
        const uint startDepth = 0u;
#endif

        if (!payload.done)
        {
            for (uint depth = startDepth; depth < g_MaxBounces; ++depth)
            {
                payload.depth = depth;

                RayDesc ray;
                ray.Origin = payload.origin;
                ray.Direction = payload.direction;
                ray.TMin = 1e-4f;
                ray.TMax = 1e6f;

                const uint rayFlags =
#if USE_VISIBILITY_BUFFER
                    depth >= 2u ? RAY_FLAG_FORCE_OPAQUE : RAY_FLAG_NONE;
#else
                    RAY_FLAG_NONE;
#endif
                TraceRay(u_SceneTLAS, rayFlags, 0xff, 0, 0, 0, ray, payload);

                if (payload.done)
                {
                    break;
                }
            }
        }

        accumulatedDiffRadiance += payload.diffRadiance;
        accumulatedSpecRadiance += payload.specRadiance;
        accumulatedDiffHitDist += payload.diffHitDistance;
        accumulatedSpecHitDist += payload.specHitDistance;

        if (sampleIdx == 0u)
        {
            primaryAlbedo = payload.primaryAlbedo;
            primaryEmissive = payload.primaryEmissive;
            primaryPositionWS = payload.primaryPositionWS;
            primaryNormalWS = payload.primaryNormalWS;
            primaryRoughness = payload.primaryRoughness;
            primaryHit = payload.primaryHit;
        }
    }

    const float invSamples = 1.0f / float(g_SamplesPerPixel);
    const float3 diffRadianceAvg = accumulatedDiffRadiance * invSamples;
    const float3 specRadianceAvg = accumulatedSpecRadiance * invSamples;
    const float diffHitDistAvg = accumulatedDiffHitDist * invSamples;
    const float specHitDistAvg = accumulatedSpecHitDist * invSamples;

    t_OutEmissive[launchId] = float4(primaryEmissive, 1.0f);

    if (primaryHit)
    {
        t_OutAlbedo[launchId] = float4(primaryAlbedo, 1.0f);
        const float viewZ = mul(b_CameraBuffer.view, float4(primaryPositionWS, 1.0f)).z;
        const float normDiffHitDist = nrd_reblur_get_norm_hit_dist(diffHitDistAvg, viewZ, g_HitDistParams, 1.0f);
        const float normSpecHitDist =
            nrd_reblur_get_norm_hit_dist(specHitDistAvg, viewZ, g_HitDistParams, primaryRoughness);

        t_OutDiffRadianceHitDist[launchId] =
            nrd_reblur_pack_radiance_and_norm_hit_dist(diffRadianceAvg, normDiffHitDist, true);
        t_OutSpecRadianceHitDist[launchId] =
            nrd_reblur_pack_radiance_and_norm_hit_dist(specRadianceAvg, normSpecHitDist, true);
        t_OutViewZ[launchId] = viewZ;
        t_OutNormalRoughness[launchId] =
            nrd_pack_normal_and_roughness(primaryNormalWS, primaryRoughness, NRD_MATERIAL_ID_PBR_OPAQUE);
    }
    else
    {
        t_OutAlbedo[launchId] = float4(0.0f);
        t_OutDiffRadianceHitDist[launchId] = nrd_reblur_pack_radiance_and_norm_hit_dist(float3(0.0f), 0.0f, true);
        t_OutSpecRadianceHitDist[launchId] = nrd_reblur_pack_radiance_and_norm_hit_dist(float3(0.0f), 0.0f, true);
        t_OutViewZ[launchId] = -NRD_FP16_MAX_VALUE;
        t_OutNormalRoughness[launchId] = float4(0.0f);
    }
}
