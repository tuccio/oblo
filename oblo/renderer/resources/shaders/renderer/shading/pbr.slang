module pbr;

import renderer.constants;
import renderer.math;

public struct pbr_material
{
    public float3 albedo;
    public float metalness;
    public float roughness;
    public float ior;
    public float3 emissive;
};

public float pbr_distribution_ggx(float NdotH, float alpha2)
{
    if (NdotH <= 0.0f)
    {
        return 0.0f;
    }

    const float f = 1.0f + (NdotH * alpha2 - NdotH) * NdotH;
    return alpha2 / (FLOAT_PI * f * f);
}

public float pbr_fresnel_schlick(float cosTheta, float F0)
{
    return F0 + (1.0f - F0) * pow5(1.0f - cosTheta);
}

public float3 pbr_fresnel_schlick(float cosTheta, float3 F0)
{
    return F0 + (1.0f - F0) * pow5(1.0f - cosTheta);
}

public float pbr_fresnel_diffuse_disney(float cosTheta, float F90)
{
    return 1.0f + (F90 - 1.0f) * pow5(1.0f - cosTheta);
}

public float pbr_f0(float ior)
{
    const float F0sqrt = (ior - 1.0f) / (ior + 1.0f);
    return F0sqrt * F0sqrt;
}

public float pbr_f90(float cosTheta, float roughness)
{
    return 0.5f + 2.0f * roughness * pow2(cosTheta);
}

public float pbr_shadowing_schlick_smith_ggx(float NdotV, float NdotL, float alpha2)
{
    const float Gv = NdotV / (NdotV * (1.0f - alpha2) + alpha2);
    const float Gl = NdotL / (NdotL * (1.0f - alpha2) + alpha2);
    return Gv * Gl;
}

public float3 pbr_brdf(float3 N, float3 V, float3 L, pbr_material m)
{
    const float alpha2 = max(m.roughness * m.roughness, 1e-3f);
    const float3 H = normalize(V + L);

    const float NdotV = max(dot(N, V), 1e-5f);
    const float NdotL = max(dot(N, L), 1e-5f);
    const float NdotH = max(dot(N, H), 0.0f);
    const float LdotH = max(dot(L, H), 0.0f);

    const float F90 = pbr_f90(LdotH, m.roughness);
    const float Fd = pbr_fresnel_diffuse_disney(NdotL, F90) * pbr_fresnel_diffuse_disney(NdotV, F90);
    const float diffuse = NdotL * Fd * FLOAT_INV_PI;

    const float3 F0 = lerp(float3(pbr_f0(m.ior)), m.albedo, m.metalness);
    const float D = pbr_distribution_ggx(NdotH, alpha2);
    const float G = pbr_shadowing_schlick_smith_ggx(NdotV, NdotL, alpha2);
    const float3 F = pbr_fresnel_schlick(LdotH, F0);
    const float3 specular = (D * G * F) / (4.0f * NdotV * NdotL) * NdotL;

    return diffuse * m.albedo * (1.0f - m.metalness) * (1.0f - F) + specular;
}

public float3 pbr_brdf_diffuse(float3 N, float3 V, float3 L, pbr_material m)
{
    const float3 H = normalize(V + L);

    const float NdotV = max(dot(N, V), 1e-5f);
    const float NdotL = max(dot(N, L), 1e-5f);
    const float LdotH = max(dot(L, H), 0.0f);

    const float F90 = pbr_f90(LdotH, m.roughness);
    const float Fd = pbr_fresnel_diffuse_disney(NdotL, F90) * pbr_fresnel_diffuse_disney(NdotV, F90);
    const float diffuse = NdotL * Fd * FLOAT_INV_PI;

    return m.albedo * diffuse * (1.0f - m.metalness);
}
