#ifndef OBLO_RENDERER_NRD_GLSL
#define OBLO_RENDERER_NRD_GLSL

const float NRD_FP16_MAX = 65504.0;

vec2 nrd_oct_encode(vec3 n)
{
    n /= (abs(n.x) + abs(n.y) + abs(n.z) + 1e-7);

    if (n.z < 0.0)
    {
        vec2 s = vec2(n.x >= 0.0 ? 1.0 : -1.0, n.y >= 0.0 ? 1.0 : -1.0);
        n.xy = (1.0 - abs(n.yx)) * s;
    }

    return n.xy * 0.5 + 0.5;
}

// Matches NRD_NORMAL_ENCODING = 2 (R10_G10_B10_A2_UNORM) and NRD_ROUGHNESS_ENCODING = 1 (LINEAR)
vec4 nrd_pack_normal_roughness(vec3 n, float linearRoughness, float materialID)
{
    vec2 oct = nrd_oct_encode(n);
    return vec4(clamp(oct, 0.0, 1.0), clamp(linearRoughness, 0.0, 1.0), clamp(materialID / 3.0, 0.0, 1.0));
}

// Matches SIGMA_FrontEnd_PackPenumbra(hitDist, tanAngularRadius)
float nrd_sigma_pack_penumbra(float hitDist, float tanAngularRadius)
{
    if (hitDist < 0.0 || hitDist >= NRD_FP16_MAX)
    {
        return NRD_FP16_MAX;
    }

    return min(hitDist * tanAngularRadius, 65000.0);
}

#endif
