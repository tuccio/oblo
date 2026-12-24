import renderer.camera;
import renderer.geometry.barycentric;
import renderer.geometry.ray;
import renderer.instances;
import renderer.meshes.mesh_attributes;
import renderer.meshes.mesh_handle;
import renderer.meshes.mesh_indices;
import renderer.meshes.mesh_table;
import renderer.motion_vectors;
import renderer.transform;
import visibility.visibility_buffer;
import visibility.visibility_utils;

[[vk::binding(0, 0)]] [[vk::image_format("rg16f")]] RWTexture2D<float2> t_OutMotionVectors;
[[vk::binding(1, 0)]] [[vk::image_format("r8")]] RWTexture2D<float> t_OutDisocclusionMask;
[[vk::binding(5, 0)]] Texture2D<float> t_InLastFrameDepth;
[[vk::binding(6, 0)]] [[vk::image_format("rg32ui")]] RWTexture2D<uint2> t_InVisibilityBuffer;
[[vk::binding(16, 0)]] ConstantBuffer<camera_buffer> b_CameraBuffer;

struct extra_buffers_output
{
    float2 motionVectors;
    float disocclusion;
};

extra_buffers_output calculate_outputs<let OutDisocclusion : bool>(
    visibility_buffer_data vb, int2 coords, uint2 resolution)
{
    extra_buffers_output r;
    r.motionVectors = float2(0.0f);
    r.disocclusion = 1.0f;

    const mesh_handle mesh = get_instance_data(vb.instanceTableId, MeshHandles, vb.instanceId);
    const transform xform = get_instance_data(vb.instanceTableId, TransformBuffer, vb.instanceId);

    const mesh_table meshTable = mesh_table_fetch(mesh);
    const uint3 vertexIndices = mesh_get_meshlet_indices(meshTable, mesh, vb.meshletId, vb.meshletTriangleId);

    geo_triangle triangleWS;
    geo_triangle prevTriangleWS;

    [unroll]
    for (uint i = 0u; i < 3u; ++i)
    {
        const uint vertexId = vertexIndices[i];
        const float4 vertexPosition = float4(mesh_get_position(meshTable, vertexId), 1.0f);
        triangleWS.v[i] = mul(xform.localToWorld, vertexPosition).xyz;
        prevTriangleWS.v[i] = mul(xform.lastFrameLocalToWorld, vertexPosition).xyz;
    }

    const float2 ndc = screen_to_ndc(uint2(coords), resolution);
    const ray cameraRay = visibility_calculate_camera_ray(b_CameraBuffer, ndc);

    float intersectionDistance;
    if (!distance_from_triangle_plane(cameraRay, triangleWS, intersectionDistance))
    {
        return r;
    }

    const float3 positionWS = ray_point_at(cameraRay, intersectionDistance);

    barycentric_coords bc;
    barycentric_calculate(bc, triangleWS.v, positionWS);

    const float3 curPositionWS = barycentric_interpolate(bc, triangleWS.v);
    const float3 prevPositionWS = barycentric_interpolate(bc, prevTriangleWS.v);
    const float2 curNDC = visibility_calculate_position_ndc_2d(b_CameraBuffer.viewProjection, curPositionWS);
    const float2 prevNDC = visibility_calculate_position_ndc_2d(b_CameraBuffer.lastFrameViewProjection, prevPositionWS);
    r.motionVectors = curNDC - prevNDC;

    if (OutDisocclusion)
    {
        const int2 pixelOffset = int2(float2(resolution) * r.motionVectors + float2(0.5f));
        const int2 oldCoords = coords - pixelOffset;

        if (oldCoords.x < 0 || oldCoords.y < 0 || oldCoords.x >= int(resolution.x) || oldCoords.y >= int(resolution.y))
        {
            r.disocclusion = 1.0f;
        }
        else
        {
            const float oldSampledDepth = t_InLastFrameDepth.Load(int3(oldCoords, 0));
            const float oldLinearDepth = camera_linearize_depth_ndc(b_CameraBuffer, oldSampledDepth);
            const float currentLinearDepth = -mul(b_CameraBuffer.view, float4(positionWS, 1.0f)).z;

            const float disocclusionTolerance = 3.0f;
            r.disocclusion = oldLinearDepth > currentLinearDepth + disocclusionTolerance ? 1.0f : 0.0f;
        }
    }

    return r;
}

void dispatch_extra_buffers<let OutMotionVectors : bool, let OutDisocclusion : bool>(uint3 dispatchThreadId)
{
    uint2 resolution;
    t_InVisibilityBuffer.GetDimensions(resolution.x, resolution.y);

    const uint2 screenPos = dispatchThreadId.xy;

    if (screenPos.x >= resolution.x || screenPos.y >= resolution.y)
    {
        return;
    }

    const uint2 vbPixel = t_InVisibilityBuffer[screenPos];
    extra_buffers_output r;
    r.motionVectors = float2(0.0f);
    r.disocclusion = 1.0f;

    visibility_buffer_data vb;

    if (visibility_buffer_parse(vbPixel, vb))
    {
        r = calculate_outputs<OutDisocclusion>(vb, int2(screenPos), resolution);
    }

    if (OutMotionVectors)
    {
        t_OutMotionVectors[screenPos] = motion_vectors_encode(r.motionVectors);
    }

    if (OutDisocclusion)
    {
        t_OutDisocclusionMask[screenPos] = r.disocclusion;
    }
}

[shader("compute")]
[numthreads(8, 8, 1)]
void main_motion_vectors(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    dispatch_extra_buffers<true, false>(dispatchThreadId);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void main_disocclusion(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    dispatch_extra_buffers<false, true>(dispatchThreadId);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void main_both(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    dispatch_extra_buffers<true, true>(dispatchThreadId);
}
