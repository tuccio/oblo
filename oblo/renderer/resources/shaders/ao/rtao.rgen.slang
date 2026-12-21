import renderer.camera;
import renderer.config;
import renderer.debug.printf;
import renderer.geometry.barycentric;
import renderer.geometry.ray;
import renderer.instances;
import renderer.meshes.mesh_attributes;
import renderer.meshes.mesh_handle;
import renderer.meshes.mesh_indices;
import renderer.meshes.mesh_table;
import renderer.random.random;
import renderer.random.sampling;
import renderer.transform;
import visibility.visibility_buffer;

[[vk::binding(8, 0)]] RaytracingAccelerationStructure u_SceneTLAS;

[[vk::binding(4, 0)]] [[vk::image_format("r8")]] RWTexture2D<float> t_InDisocclusionMask;
[[vk::binding(5, 0)]] [[vk::image_format("rg16f")]] RWTexture2D<float2> t_InMotionVectors;

[[vk::binding(11, 0)]] [[vk::image_format("rg32ui")]] RWTexture2D<uint2> t_InVisibilityBuffer;

[[vk::binding(12, 0)]] Texture2D<float> t_InHistory;
[[vk::binding(13, 0)]] [[vk::image_format("r8")]] RWTexture2D<float> t_OutAO;
[[vk::binding(14, 0)]] [[vk::image_format("r8ui")]] RWTexture2D<uint> t_InOutSamplesCount;

[[vk::binding(16, 0)]] ConstantBuffer<camera_buffer> b_CameraBuffer;

struct push_constants
{
    uint randomSeed;
    float aoBias;
    float aoMaxDistance;
    float aoMaxHistoryWeight;
};

[[vk::push_constant]] push_constants c_PushConstants;

struct ao_payload
{
    float hitDistance;
};

uint linearize_launch_id()
{
    const uint3 id = DispatchRaysIndex();
    const uint3 size = DispatchRaysDimensions();
    return id.y * size.x + id.x;
}

[shader("raygeneration")]
void main()
{
    const float tMin = c_PushConstants.aoBias;
    const float tMax = c_PushConstants.aoMaxDistance;

    uint seed = random_seed(linearize_launch_id(), c_PushConstants.randomSeed);

    const uint2 screenPos = DispatchRaysIndex().xy;
    const uint2 resolution = DispatchRaysDimensions().xy;

    const uint2 visBufferData = t_InVisibilityBuffer[screenPos];

    float ambientOcclusion = 0.0f;
    visibility_buffer_data vb;

    if (visibility_buffer_parse(visBufferData, vb))
    {
        const mesh_handle mesh = get_instance_data(vb.instanceTableId, MeshHandles, vb.instanceId);
        const transform xform = get_instance_data(vb.instanceTableId, TransformBuffer, vb.instanceId);

        geo_triangle triangleWS;
        float3 triangleNormal[3];

        const mesh_table meshTable = mesh_table_fetch(mesh);
        const uint3 vertexIndices = mesh_get_meshlet_indices(meshTable, mesh, vb.meshletId, vb.meshletTriangleId);

        [unroll]
        for (uint i = 0u; i < 3u; ++i)
        {
            const uint vertexId = vertexIndices[i];
            const float3 vertexPosition = mesh_get_position(meshTable, vertexId);
            triangleWS.v[i] = mul(xform.localToWorld, float4(vertexPosition, 1.0f)).xyz;
            triangleNormal[i] = mesh_get_normal(meshTable, vertexId);
        }

        const float2 ndc = screen_to_ndc(screenPos, resolution);
        ray cameraRay;
        cameraRay.origin = b_CameraBuffer.position;
        cameraRay.direction = camera_ray_direction(b_CameraBuffer, ndc);

        float intersectionDistance;
        const bool isHit = distance_from_triangle_plane(cameraRay, triangleWS, intersectionDistance);

        if (OBLO_DEBUG_PRINTF_ENABLED && !isHit)
        {
            printf("[ASSERT] rtao camera ray missed triangle plane at (%u, %u)\n", screenPos.x, screenPos.y);
        }

        const float3 positionWS = ray_point_at(cameraRay, intersectionDistance);

        barycentric_coords bc;
        barycentric_calculate(bc, triangleWS.v, positionWS);

        const float3 normalMS = barycentric_interpolate(bc, triangleNormal);
        const float3 normalWS = normalize(mul((float3x3)xform.normalMatrix, normalMS));

        const float3 direction = random_sample_cosine_hemisphere(normalWS, random_uniform_2d(seed));

        RayDesc rayDesc;
        rayDesc.Origin = positionWS;
        rayDesc.TMin = tMin;
        rayDesc.Direction = direction;
        rayDesc.TMax = tMax;

        ao_payload payload;
        payload.hitDistance = -1.0f;

        TraceRay(
            u_SceneTLAS,
            RAY_FLAG_NONE,
            0xff,
            0,
            0,
            0,
            rayDesc,
            payload);

        const float hitDist = payload.hitDistance < 0.0f ? tMax : payload.hitDistance;
        ambientOcclusion = clamp(hitDist / max(tMax, 1e-4f), 0.0f, 1.0f);
    }
    else
    {
        ambientOcclusion = 1.0f;
    }

    t_OutAO[screenPos] = ambientOcclusion;
}
