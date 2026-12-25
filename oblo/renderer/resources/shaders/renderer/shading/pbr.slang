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
    public float coatWeight;
    public float coatRoughness;
    public float coatIOR;
    public float coatDarkening;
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

// Height-correlated Smith-GGX visibility term V = G / (4 * NdotV * NdotL).
// Expects alpha2 = alpha^2 = roughness^4 (matching pbr_distribution_ggx).
//
// Reference:
// - E. Heitz (2014), "Understanding the Masking-Shadowing Function in Microfacet-Based BRDFs", JCGT 3(2).
public float pbr_visibility_smith_ggx_correlated(float NdotV, float NdotL, float alpha2)
{
    const float GGXV = NdotL * sqrt(NdotV * NdotV * (1.0f - alpha2) + alpha2);
    const float GGXL = NdotV * sqrt(NdotL * NdotL * (1.0f - alpha2) + alpha2);
    return 0.5f / max(GGXV + GGXL, 1e-5f);
}

// Analytic OpenPBR coat darkening from internal total reflection between the base layer
// and the underside of a dielectric clearcoat.
//
// Reference:
// - Autodesk & Adobe (2024), "OpenPBR Surface Specification v1.0", Coat Darkening.
public float3 pbr_coat_darkening(float3 baseColor, float coatWeight, float coatIOR, float coatDarkening)
{
    if (coatWeight <= 0.0f || coatDarkening <= 0.0f)
    {
        return baseColor;
    }

    // Internal diffuse reflectance Kr approximation from OpenPBR / Fresnel internal reflection
    const float Kr = 1.0f - (1.0f - pbr_f0(coatIOR)) / (coatIOR * coatIOR);
    const float3 darkened = ((1.0f - Kr) * baseColor) / max(float3(1.0f) - Kr * baseColor, float3(1e-4f));
    return lerp(baseColor, darkened, saturate(coatWeight * coatDarkening));
}

public float3 pbr_brdf(float3 N, float3 V, float3 L, pbr_material m)
{
    const float alpha = max(m.roughness * m.roughness, 1e-3f);
    const float alpha2 = alpha * alpha;
    const float3 H = normalize(V + L);

    const float NdotV = max(dot(N, V), 1e-5f);
    const float NdotL = max(dot(N, L), 1e-5f);
    const float NdotH = max(dot(N, H), 0.0f);
    const float LdotH = max(dot(L, H), 0.0f);

    const float3 effectiveAlbedo = pbr_coat_darkening(m.albedo, m.coatWeight, m.coatIOR, m.coatDarkening);

    const float F90 = pbr_f90(LdotH, m.roughness);
    const float Fd = pbr_fresnel_diffuse_disney(NdotL, F90) * pbr_fresnel_diffuse_disney(NdotV, F90);
    const float diffuse = NdotL * Fd * FLOAT_INV_PI;

    const float3 F0 = lerp(float3(pbr_f0(m.ior)), m.albedo, m.metalness);
    const float D = pbr_distribution_ggx(NdotH, alpha2);
    const float Vis = pbr_visibility_smith_ggx_correlated(NdotV, NdotL, alpha2);
    const float3 F = pbr_fresnel_schlick(LdotH, F0);
    const float3 specular = D * Vis * F * NdotL;

    float3 result = diffuse * effectiveAlbedo * (1.0f - m.metalness) * (1.0f - F) + specular;

    // OpenPBR dielectric clearcoat slab layered on top of the base BRDF.
    if (m.coatWeight > 0.0f)
    {
        const float coatAlpha = max(m.coatRoughness * m.coatRoughness, 1e-3f);
        const float coatAlpha2 = coatAlpha * coatAlpha;
        const float coatF0 = pbr_f0(m.coatIOR);
        const float coatF = pbr_fresnel_schlick(LdotH, coatF0) * m.coatWeight;
        const float coatD = pbr_distribution_ggx(NdotH, coatAlpha2);
        const float coatVis = pbr_visibility_smith_ggx_correlated(NdotV, NdotL, coatAlpha2);
        const float coatSpec = coatD * coatVis * coatF * NdotL;

        result = result * (1.0f - coatF) + coatSpec;
    }

    return result;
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

// Analytic approximation of the split-sum GGX Environment BRDF (DFG) LUT.
// Returns (scale, bias) such that the integrated specular reflectance is F0 * dfg.x + dfg.y.
// Note: models single-scattering GGX only; replace with a multi-scattering / Kulla-Conty LUT
// if very rough metals need full energy compensation.
//
// References:
// - D. Lazarov (2013), "Getting More Physical in Call of Duty: Black Ops II", SIGGRAPH PBS course.
// - B. Karis (2014), "Physically Based Shading on Mobile", Unreal Engine 4 blog (EnvBRDFApprox).
public float2 pbr_env_brdf_approx(float roughness, float NdotV)
{
    const float4 c0 = float4(-1.0f, -0.0275f, -0.572f, 0.022f);
    const float4 c1 = float4(1.0f, 0.0425f, 1.04f, -0.04f);
    const float4 r = roughness * c0 + c1;
    const float a004 = min(r.x * r.x, exp2(-9.28f * NdotV)) * r.x + r.y;
    return float2(-1.04f, 1.04f) * a004 + r.zw;
}

// Analytic multi-scattering energy compensation for split-sum GGX IBL/reflections.
// Compensates for the energy lost by single-scattering microfacet BRDFs at high roughness.
//
// Reference:
// - C. J. Fdez-Agüera (2019), "A Multiple-Scattering Microfacet Model for Real-Time Image-Based Lighting", JCGT 8(1).
public float3 pbr_env_brdf_multiscatter(float3 F0, float2 dfg)
{
    const float3 FssEss = F0 * dfg.x + dfg.y;
    const float Ess = dfg.x + dfg.y;
    const float Ems = saturate(1.0f - Ess);
    const float3 Favg = F0 + (1.0f - F0) / 21.0f;
    const float3 Fms = FssEss * Favg / max(float3(1.0f) - Ems * Favg, float3(1e-4f));
    return FssEss + Fms * Ems;
}

// Roughness- and view-angle-dependent specular occlusion derived from diffuse AO.
//
// Reference:
// - S. Lagarde & C. de Rousiers (2014), "Moving Frostbite to Physically Based Rendering",
//   SIGGRAPH PBS course, Section 4.10.2 (Eq. 80).
public float pbr_specular_occlusion(float NdotV, float ao, float roughness)
{
    return clamp(pow(NdotV + ao, exp2(-16.0f * roughness - 1.0f)) - 1.0f + ao, 0.0f, 1.0f);
}
