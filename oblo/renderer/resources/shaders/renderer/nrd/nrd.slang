module nrd;

// Slang compiles HLSL directly — no #define NRD_GLSL or [flatten] CMake patch required!
#include <NRD.hlsli>

// NRD uses 2 bits to avoid blurring across different material IDs
public static const uint NRD_MATERIAL_ID_PBR_OPAQUE = 0u;
public static const float NRD_FP16_MAX_VALUE = NRD_FP16_MAX;

public float4 nrd_pack_normal_and_roughness(float3 normalWS, float roughness, uint materialId)
{
    return NRD_FrontEnd_PackNormalAndRoughness(normalWS, roughness, materialId);
}

public float4 nrd_unpack_normal_and_roughness(float4 packed)
{
    return NRD_FrontEnd_UnpackNormalAndRoughness(packed);
}

public float nrd_pack_penumbra(float hitDist, float tanAngularRadius)
{
    return SIGMA_FrontEnd_PackPenumbra(hitDist, tanAngularRadius);
}

public float nrd_pack_penumbra_local(float hitDist, float distanceToLight, float lightSize)
{
    return SIGMA_FrontEnd_PackPenumbra(hitDist, distanceToLight, lightSize);
}

public float nrd_sigma_unpack_shadow(float shadow)
{
    return SIGMA_BackEnd_UnpackShadow(shadow);
}

public float4 nrd_reblur_unpack_radiance_and_norm_hit_dist(float4 packed)
{
    return REBLUR_BackEnd_UnpackRadianceAndNormHitDist(packed);
}

public float4 nrd_reblur_pack_radiance_and_norm_hit_dist(float3 radiance, float normHitDist, bool sanitize)
{
    return REBLUR_FrontEnd_PackRadianceAndNormHitDist(radiance, normHitDist, sanitize);
}

public float nrd_reblur_get_norm_hit_dist(float hitDist, float viewZ, float3 hitDistParams, float roughness)
{
    return REBLUR_FrontEnd_GetNormHitDist(hitDist, viewZ, hitDistParams, roughness);
}
