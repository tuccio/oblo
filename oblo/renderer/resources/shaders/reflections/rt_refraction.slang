import deferred.gbuffer;
import renderer.camera;
import renderer.geometry.barycentric;
import renderer.instance_id;
import renderer.instances;
import renderer.lights;
import renderer.material;
import renderer.meshes.mesh_attributes;
import renderer.meshes.mesh_handle;
import renderer.meshes.mesh_indices_rt;
import renderer.meshes.mesh_table;
import renderer.quad;
import renderer.shading.pbr;
import renderer.shading.pbr_utility;
import renderer.textures;
import skybox.skybox_utility;
import visibility.visibility_buffer;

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

[[vk::binding(8, 0)]]
RaytracingAccelerationStructure u_SceneTLAS;

[[vk::binding(10, 0)]]
Texture2D<float> t_InDepthBuffer;
[[vk::binding(11, 0), vk::image_format("rgb10_a2")]]
RWTexture2D<float4> t_InGBuffer1;
[[vk::binding(12, 0), vk::image_format("rg32ui")]]
RWTexture2D<uint2> t_InVisibilityBuffer;
[[vk::binding(13, 0), vk::image_format("rgba16f")]]
RWTexture2D<float4> t_InShadedImage;
[[vk::binding(14, 0), vk::image_format("rgba16f")]]
RWTexture2D<float4> t_OutShadedImage;

[[vk::binding(16, 0)]]
ConstantBuffer<camera_buffer> b_CameraBuffer;

float3 sample_skybox(float3 dir)
{
    const float2 uv = skybox_uv_from_ray_direction(dir);
    return texture_sample_2d_lod(b_SkyboxSettings.g_SkyboxTexture, sampler_id.linear_repeat, uv, 0.0f).xyz *
        b_SkyboxSettings.g_SkyboxMultiplier;
}

float3 shade_refract_hit(float3 hitPosWS, float3 hitNormalWS, float3 viewWS, pbr_material pbr)
{
    float3 color = pbr.emissive;

    // Simple ambient sky hemisphere approximation so interior refracted hits (like cores/floors) aren't black.
    const float skyFactor = 0.5f + 0.5f * hitNormalWS.y;
    const float3 ambient = sample_skybox(hitNormalWS) * (0.35f + 0.35f * skyFactor);
    color += pbr.albedo * ambient * (1.0f - pbr.metalness);

    for (uint lightIndex = 0u; lightIndex < b_LightConfig.lightsCount; ++lightIndex)
    {
        float3 L;
        const float3 contribution = light_contribution(b_LightData[lightIndex], hitPosWS, L);
        color += contribution * pbr_brdf(hitNormalWS, viewWS, L, pbr);
    }

    return color;
}

[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 groupId: SV_GroupID, uint groupIndex: SV_GroupIndex)
{
    const uint2 screenPos = groupId.xy * 8u + quad_remap_lane_8x8(groupIndex);

    uint2 resolution;
    t_InShadedImage.GetDimensions(resolution.x, resolution.y);

    if (screenPos.x >= resolution.x || screenPos.y >= resolution.y)
    {
        return;
    }

    const float4 baseShaded = t_InShadedImage[screenPos];

    const uint2 visData = t_InVisibilityBuffer[screenPos];
    visibility_buffer_data vb;
    if (!visibility_buffer_parse(visData, vb))
    {
        t_OutShadedImage[screenPos] = baseShaded;
        return;
    }

    const gpu_material mat = get_instance_data(vb.instanceTableId, Materials, vb.instanceId);
    if (mat.transmissionWeight <= 0.0f)
    {
        t_OutShadedImage[screenPos] = baseShaded;
        return;
    }

    float3 positionWS;
    if (!camera_reconstruct_world_position(b_CameraBuffer, t_InDepthBuffer, screenPos, resolution, positionWS))
    {
        t_OutShadedImage[screenPos] = baseShaded;
        return;
    }

    gbuffer1 g1;
    gbuffer_unpack(g1, t_InGBuffer1[screenPos]);
    const float3 normalWS = normalize(g1.normal);
    const float3 viewWS = normalize(b_CameraBuffer.position - positionWS);
    const float NdotV = max(dot(normalWS, viewWS), 1e-5f);

    const float ior = max(mat.ior, 1.0f);
    const float F0 = pbr_f0(ior);
    const float F = pbr_fresnel_schlick(NdotV, F0);
    const float3 rayDir = -viewWS;
    float3 refractDir = refract(rayDir, normalWS, 1.0f / ior);
    const bool tir = dot(refractDir, refractDir) < 1e-4f;
    if (tir)
    {
        refractDir = reflect(rayDir, normalWS);
    }
    refractDir = normalize(refractDir);

    RayDesc rayDesc;
    rayDesc.Origin = positionWS + (tir ? normalWS : -normalWS) * 0.01f;
    rayDesc.Direction = refractDir;
    rayDesc.TMin = 0.01f;
    rayDesc.TMax = 40.0f;

    RayQuery<RAY_FLAG_FORCE_OPAQUE> query;
    query.TraceRayInline(u_SceneTLAS, RAY_FLAG_NONE, 0xff, rayDesc);
    query.Proceed();

    float3 transmitted;
    float opticalDist = 0.8f;

    if (query.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
    {
        opticalDist = min(query.CommittedRayT(), 2.5f);

        uint instanceTableId;
        uint instanceId;
        instance_parse_global_id(query.CommittedInstanceID(), instanceTableId, instanceId);

        const mesh_handle hitMesh = get_instance_data(instanceTableId, MeshHandles, instanceId);
        const gpu_material hitMat = get_instance_data(instanceTableId, Materials, instanceId);

        const float2 hitBary = query.CommittedTriangleBarycentrics();
        barycentric_coords bc;
        bc.lambda = float3(1.0f - hitBary.x - hitBary.y, hitBary.x, hitBary.y);

        const mesh_table meshTable = mesh_table_fetch(hitMesh);
        const uint3 vertexIndices = mesh_get_primitive_indices(meshTable, hitMesh, query.CommittedPrimitiveIndex());

        float3 triNormal[3];
        float2 triUV0[3];
        [unroll]
        for (uint i = 0u; i < 3u; ++i)
        {
            const uint vid = vertexIndices[i];
            triNormal[i] = mesh_get_normal(meshTable, vid);
            triUV0[i] = mesh_get_uv0(meshTable, vid);
        }

        const float3x4 w2o = query.CommittedWorldToObject3x4();
        float3 hitNormalWS = normalize(mul(barycentric_interpolate(bc, triNormal), (float3x3) w2o));
        if (dot(hitNormalWS, -rayDesc.Direction) < 0.0f)
        {
            hitNormalWS = -hitNormalWS;
        }
        const float2 hitUV0 = barycentric_interpolate(bc, triUV0);
        const float3 hitPosWS = rayDesc.Origin + rayDesc.Direction * query.CommittedRayT();
        const pbr_material hitPbr = pbr_extract_parameters_lod(hitMat, hitUV0, 0.0f);

        // If we hit the back face of a transmissive shell, trace one exit ray to see the scene behind it.
        if (hitMat.transmissionWeight > 0.0f)
        {
            float3 exitDir = refract(rayDesc.Direction, hitNormalWS, ior);
            if (dot(exitDir, exitDir) < 1e-4f)
            {
                exitDir = reflect(rayDesc.Direction, hitNormalWS);
            }
            exitDir = normalize(exitDir);

            RayDesc exitRay;
            exitRay.Origin = hitPosWS - hitNormalWS * 0.01f;
            exitRay.Direction = exitDir;
            exitRay.TMin = 0.01f;
            exitRay.TMax = 40.0f;

            RayQuery<RAY_FLAG_FORCE_OPAQUE> exitQuery;
            exitQuery.TraceRayInline(u_SceneTLAS, RAY_FLAG_NONE, 0xff, exitRay);
            exitQuery.Proceed();

            if (exitQuery.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
            {
                uint eTableId;
                uint eInstId;
                instance_parse_global_id(exitQuery.CommittedInstanceID(), eTableId, eInstId);
                const mesh_handle eMesh = get_instance_data(eTableId, MeshHandles, eInstId);
                const gpu_material eMat = get_instance_data(eTableId, Materials, eInstId);
                const float2 eBary = exitQuery.CommittedTriangleBarycentrics();
                barycentric_coords ebc;
                ebc.lambda = float3(1.0f - eBary.x - eBary.y, eBary.x, eBary.y);
                const mesh_table eTable = mesh_table_fetch(eMesh);
                const uint3 eIdx = mesh_get_primitive_indices(eTable, eMesh, exitQuery.CommittedPrimitiveIndex());
                float3 eNorm[3];
                float2 eUV[3];
                [unroll]
                for (uint i = 0u; i < 3u; ++i)
                {
                    eNorm[i] = mesh_get_normal(eTable, eIdx[i]);
                    eUV[i] = mesh_get_uv0(eTable, eIdx[i]);
                }
                float3 eNormalWS = normalize(mul(barycentric_interpolate(ebc, eNorm), (float3x3) exitQuery.CommittedWorldToObject3x4()));
                if (dot(eNormalWS, -exitRay.Direction) < 0.0f)
                {
                    eNormalWS = -eNormalWS;
                }
                const float3 ePosWS = exitRay.Origin + exitRay.Direction * exitQuery.CommittedRayT();
                const pbr_material ePbr = pbr_extract_parameters_lod(eMat, barycentric_interpolate(ebc, eUV), 0.0f);
                transmitted = shade_refract_hit(ePosWS, eNormalWS, -exitRay.Direction, ePbr);
            }
            else
            {
                transmitted = sample_skybox(exitRay.Direction);
            }
        }
        else
        {
            transmitted = shade_refract_hit(hitPosWS, hitNormalWS, -rayDesc.Direction, hitPbr);
        }
    }
    else
    {
        transmitted = sample_skybox(rayDesc.Direction);
    }

    // Beer-Lambert absorption through colored glass (thick paths look richer/darker).
    const float3 absorption = max(float3(1.0f) - mat.albedo, float3(0.0f));
    const float3 transmittance = exp(-absorption * opticalDist * 2.5f);
    const float3 glassColor = transmitted * transmittance * (1.0f - F) * saturate(mat.transmissionWeight);

    t_OutShadedImage[screenPos] = float4(baseShaded.rgb + glassColor, baseShaded.a);
}
