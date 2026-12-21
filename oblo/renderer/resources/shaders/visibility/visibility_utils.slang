module visibility_utils;

import renderer.camera;
import renderer.geometry.barycentric;
import renderer.geometry.ray;

public ray visibility_calculate_camera_ray(camera_buffer camera, float2 positionNDC)
{
    ray cameraRay;
    cameraRay.origin = camera.position;
    cameraRay.direction = camera_ray_direction(camera, positionNDC);
    return cameraRay;
}

public float3 visibility_calculate_position(ray cameraRay, geo_triangle triangleWS)
{
    float intersectionDistance;
    distance_from_triangle_plane(cameraRay, triangleWS, intersectionDistance);
    return ray_point_at(cameraRay, intersectionDistance);
}

public float2 visibility_calculate_position_ndc_2d(float4x4 viewProjection, float3 prevPositionWS)
{
    const float4 prevPositionCS = mul(viewProjection, float4(prevPositionWS, 1.0f));
    return prevPositionCS.xy / prevPositionCS.w;
}

public bool visibility_calculate_position_and_barycentric_coords(
    uint2 screenPos,
    uint2 resolution,
    camera_buffer camera,
    geo_triangle triangleWS,
    out float3 positionWS,
    out barycentric_coords bc,
    out barycentric_coords bcDDX,
    out barycentric_coords bcDDY)
{
    const float2 ndc = screen_to_ndc(screenPos, resolution);
    const ray cameraRay = visibility_calculate_camera_ray(camera, ndc);

    float intersectionDistance;

    if (!distance_from_triangle_plane(cameraRay, triangleWS, intersectionDistance))
    {
        positionWS = float3(0.0f);
        bc = {};
        bcDDX = {};
        bcDDY = {};
        return false;
    }

    ray cameraRayDDX;
    cameraRayDDX.origin = camera.position;
    cameraRayDDX.direction = QuadReadAcrossX(cameraRay.direction);

    float intersectionDistanceDDX;
    distance_from_triangle_plane(cameraRayDDX, triangleWS, intersectionDistanceDDX);

    ray cameraRayDDY;
    cameraRayDDY.origin = camera.position;
    cameraRayDDY.direction = QuadReadAcrossY(cameraRay.direction);

    float intersectionDistanceDDY;
    distance_from_triangle_plane(cameraRayDDY, triangleWS, intersectionDistanceDDY);

    positionWS = ray_point_at(cameraRay, intersectionDistance);
    const float3 positionDDX = ray_point_at(cameraRayDDX, intersectionDistanceDDX);
    const float3 positionDDY = ray_point_at(cameraRayDDY, intersectionDistanceDDY);

    barycentric_calculate(bc, triangleWS.v, positionWS);
    barycentric_calculate(bcDDX, triangleWS.v, positionDDX);
    barycentric_calculate(bcDDY, triangleWS.v, positionDDY);

    return true;
}
