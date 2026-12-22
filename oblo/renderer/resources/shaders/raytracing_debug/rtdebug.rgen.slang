import renderer.camera;

[[vk::binding(16, 0)]] ConstantBuffer<camera_buffer> b_CameraBuffer;
[[vk::binding(11, 0)]] RaytracingAccelerationStructure u_SceneTLAS;
[[vk::binding(12, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> t_OutShadedImage;

struct color_payload
{
    float3 hitColor;
};

[shader("raygeneration")]
void main()
{
    const uint2 launchId = DispatchRaysIndex().xy;
    const uint2 launchSize = DispatchRaysDimensions().xy;
    const float2 positionNDC = screen_to_ndc(launchId, launchSize);

    RayDesc ray;
    ray.Origin = b_CameraBuffer.position;
    ray.Direction = camera_ray_direction(b_CameraBuffer, positionNDC);
    ray.TMin = 1e-2f;
    ray.TMax = 1e6f;

    color_payload payload;
    payload.hitColor = float3(0.0f);

    TraceRay(u_SceneTLAS, RAY_FLAG_FORCE_OPAQUE, 0xff, 0, 0, 0, ray, payload);

    t_OutShadedImage[launchId] = float4(payload.hitColor, 1.0f);
}
