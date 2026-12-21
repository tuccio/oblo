module skybox_utility;

import renderer.constants;

public float2 skybox_uv_from_ray_direction(float3 direction)
{
    float2 uv;
    uv.x = 0.5f + atan2(direction.z, direction.x) / (2.0f * FLOAT_PI);
    uv.y = 0.5f - asin(direction.y) / FLOAT_PI;
    return uv;
}
