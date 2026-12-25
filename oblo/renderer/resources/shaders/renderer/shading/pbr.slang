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
    public float3 coatColor;
    public float fuzzWeight;
    public float3 fuzzColor;
    public float fuzzRoughness;
    public float thinFilmWeight;
    public float thinFilmThickness;
    public float thinFilmIOR;
    public float subsurfaceWeight;
    public float3 subsurfaceColor;
    public float subsurfaceRadius;
    public float subsurfaceThickness;
    public float transmissionWeight;
};

public interface pbr_features_interface
{
    static const bool kHasCoat;
    static const bool kHasFuzz;
    static const bool kHasThinFilm;
    static const bool kHasSSS;
    static const bool kHasTransmission;
};

public struct standard_pbr_features : pbr_features_interface
{
    public static const bool kHasCoat = false;
    public static const bool kHasFuzz = false;
    public static const bool kHasThinFilm = false;
    public static const bool kHasSSS = false;
    public static const bool kHasTransmission = false;
};

public struct layered_pbr_features : pbr_features_interface
{
    public static const bool kHasCoat = true;
    public static const bool kHasFuzz = true;
    public static const bool kHasThinFilm = true;
    public static const bool kHasSSS = true;
    public static const bool kHasTransmission = true;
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

// Charlie microfiber normal distribution function for sheen / fuzz.
//
// Reference:
// - A. Conty & C. Kulla (2017), "Production Friendly Microfacet Sheen BRDF", SIGGRAPH Course.
public float pbr_distribution_charlie(float NdotH, float roughness)
{
    const float alpha = max(roughness * roughness, 1e-3f);
    const float invAlpha = 1.0f / alpha;
    const float cos2h = NdotH * NdotH;
    const float sin2h = max(1.0f - cos2h, 1e-4f);
    return (2.0f + invAlpha) * pow(sin2h, invAlpha * 0.5f) / (2.0f * FLOAT_PI);
}

// Ashikhmin visibility term paired with the Charlie sheen NDF.
public float pbr_visibility_ashikhmin(float NdotV, float NdotL)
{
    return 1.0f / max(4.0f * (NdotL + NdotV - NdotL * NdotV), 1e-5f);
}

// Fast analytical RGB thin-film interference tinting (iridescence).
// `thicknessUm` is film thickness in micrometers (e.g. 0.5 = 500 nm).
//
// Reference:
// - L. Belcour & P. Barla (2017), "A Practical Extension to Microfacet Theory for the Modeling of Varying Iridescence",
//   ACM TOG (SIGGRAPH 2017).
public float3 pbr_fresnel_thin_film(float cosTheta, float3 baseF, float filmIOR, float thicknessUm, float weight)
{
    if (weight <= 0.0f)
    {
        return baseF;
    }

    const float sinThetaT2 = (1.0f - cosTheta * cosTheta) / (filmIOR * filmIOR);
    const float cosThetaT = sqrt(max(1.0f - sinThetaT2, 0.0f));

    // Optical path difference in micrometers (double pass through film).
    const float opd = 2.0f * filmIOR * thicknessUm * cosThetaT;
    // Reference RGB wavelengths in micrometers (R=650nm, G=510nm, B=475nm).
    const float3 wavelengths = float3(0.65f, 0.51f, 0.475f);
    const float3 phase = (2.0f * FLOAT_PI * opd) / wavelengths;

    const float filmF0 = pbr_f0(filmIOR);
    const float3 interference = 0.5f + 0.5f * cos(phase);
    const float3 filmColor = lerp(float3(filmF0), float3(1.0f), interference);
    const float3 thinFilmF = saturate(lerp(baseF, filmColor, 0.75f * (1.0f - 0.5f * cosTheta)));
    return lerp(baseF, thinFilmF, saturate(weight));
}

public void pbr_brdf_split<Features : pbr_features_interface>(float3 N,
    float3 V,
    float3 L,
    pbr_material m,
    out float3 outDiffuse,
    out float3 outSpecular)
{
    const float alpha = max(m.roughness * m.roughness, 1e-3f);
    const float alpha2 = alpha * alpha;
    const float3 H = normalize(V + L);

    const float NdotV = max(dot(N, V), 1e-5f);
    const float NdotL = max(dot(N, L), 1e-5f);
    const float NdotH = max(dot(N, H), 0.0f);
    const float LdotH = max(dot(L, H), 0.0f);

    const float3 effectiveAlbedo =
        Features.kHasCoat ? pbr_coat_darkening(m.albedo, m.coatWeight, m.coatIOR, m.coatDarkening) : m.albedo;

    const float F90 = pbr_f90(LdotH, m.roughness);
    const float Fd = pbr_fresnel_diffuse_disney(NdotL, F90) * pbr_fresnel_diffuse_disney(NdotV, F90);
    const float diffuse = NdotL * Fd * FLOAT_INV_PI;

    const float3 F0 = lerp(float3(pbr_f0(m.ior)), m.albedo, m.metalness);
    const float D = pbr_distribution_ggx(NdotH, alpha2);
    const float Vis = pbr_visibility_smith_ggx_correlated(NdotV, NdotL, alpha2);
    const float3 baseF = pbr_fresnel_schlick(LdotH, F0);
    const float3 F =
        Features.kHasThinFilm ? pbr_fresnel_thin_film(LdotH, baseF, m.thinFilmIOR, m.thinFilmThickness, m.thinFilmWeight)
                              : baseF;
    const float3 specular = D * Vis * F * NdotL;

    const float transAtten = Features.kHasTransmission ? (1.0f - saturate(m.transmissionWeight)) : 1.0f;
    outDiffuse = diffuse * effectiveAlbedo * (1.0f - m.metalness) * (1.0f - F) * transAtten;
    outSpecular = specular;

    // OpenPBR dielectric clearcoat slab layered on top of the base BRDF.
    if (Features.kHasCoat && m.coatWeight > 0.0f)
    {
        const float coatAlpha = max(m.coatRoughness * m.coatRoughness, 1e-3f);
        const float coatAlpha2 = coatAlpha * coatAlpha;
        const float coatF0 = pbr_f0(m.coatIOR);
        const float coatF = pbr_fresnel_schlick(LdotH, coatF0) * m.coatWeight;
        const float coatD = pbr_distribution_ggx(NdotH, coatAlpha2);
        const float coatVis = pbr_visibility_smith_ggx_correlated(NdotV, NdotL, coatAlpha2);
        const float coatSpec = coatD * coatVis * coatF * NdotL;
        const float3 coatTint = lerp(float3(1.0f), m.coatColor, m.coatWeight);
        const float3 coatAtten = coatTint * (1.0f - coatF);

        outDiffuse *= coatAtten;
        outSpecular = outSpecular * coatAtten + coatSpec;
    }

    // OpenPBR microfiber fuzz / sheen layered on top (Conty & Kulla 2017 Charlie NDF).
    if (Features.kHasFuzz && m.fuzzWeight > 0.0f)
    {
        const float sheenD = pbr_distribution_charlie(NdotH, m.fuzzRoughness);
        const float sheenVis = pbr_visibility_ashikhmin(NdotV, NdotL);
        const float3 sheenSpec = m.fuzzColor * (sheenD * sheenVis * NdotL * m.fuzzWeight);
        const float sheenAtten = saturate(1.0f - m.fuzzWeight * 0.5f * pow5(1.0f - NdotV));
        outDiffuse *= sheenAtten;
        outSpecular = outSpecular * sheenAtten + sheenSpec;
    }
}

public void pbr_brdf_split(float3 N,
    float3 V,
    float3 L,
    pbr_material m,
    out float3 outDiffuse,
    out float3 outSpecular)
{
    pbr_brdf_split<layered_pbr_features>(N, V, L, m, outDiffuse, outSpecular);
}

public float3 pbr_brdf<F : pbr_features_interface>(float3 N, float3 V, float3 L, pbr_material m)
{
    float3 diffuse;
    float3 specular;
    pbr_brdf_split<F>(N, V, L, m, diffuse, specular);
    return diffuse + specular;
}

public float3 pbr_brdf(float3 N, float3 V, float3 L, pbr_material m)
{
    return pbr_brdf<layered_pbr_features>(N, V, L, m);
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
