module pbr_utility;

import renderer.material;
import renderer.shading.pbr;
import renderer.textures;

public struct pbr_gbuffer_parameters
{
    public float3 albedo;
    public float metalness;
    public float roughness;
    public float3 emissive;
};

public pbr_gbuffer_parameters pbr_extract_gbuffer_parameters(
    gpu_material* material, float2 uv0, float2 uv0DDX, float2 uv0DDY)
{
    pbr_gbuffer_parameters p;
    p.albedo = material->albedo;
    p.metalness = material->metalness;
    p.roughness = material->roughness;

    const uint albedoTexture = material->albedoTexture;
    if (albedoTexture != 0u)
    {
        p.albedo *= texture_sample_2d_grad(albedoTexture, sampler_id.user, uv0, uv0DDX, uv0DDY).xyz;
    }

    const uint mrTexture = material->metalnessRoughnessTexture;
    if (mrTexture != 0u)
    {
        const float4 mr = texture_sample_2d_grad(mrTexture, sampler_id.linear_repeat, uv0, uv0DDX, uv0DDY);
        p.metalness *= mr.x;
        p.roughness *= mr.y;
    }

    float3 emitted = material->emissive;

    const uint emissiveTexture = material->emissiveTexture;
    if (emissiveTexture != 0u)
    {
        emitted *= texture_sample_2d_grad(emissiveTexture, sampler_id.linear_repeat, uv0, uv0DDX, uv0DDY).xyz;
    }

    p.emissive = emitted;
    return p;
}

public pbr_material pbr_extract_parameters(gpu_material material, float2 uv0, float2 uv0DDX, float2 uv0DDY)
{
    pbr_material pbr;
    pbr.albedo = material.albedo;
    pbr.metalness = material.metalness;
    pbr.roughness = material.roughness;
    pbr.ior = material.ior;

    if (material.albedoTexture != 0u)
    {
        pbr.albedo *= texture_sample_2d_grad(material.albedoTexture, sampler_id.user, uv0, uv0DDX, uv0DDY).xyz;
    }

    if (material.metalnessRoughnessTexture != 0u)
    {
        const float4 mr =
            texture_sample_2d_grad(material.metalnessRoughnessTexture, sampler_id.linear_repeat, uv0, uv0DDX, uv0DDY);
        pbr.metalness *= mr.x;
        pbr.roughness *= mr.y;
    }

    float3 emitted = material.emissive;

    if (material.emissiveTexture != 0u)
    {
        emitted *= texture_sample_2d_grad(material.emissiveTexture, sampler_id.linear_repeat, uv0, uv0DDX, uv0DDY).xyz;
    }

    pbr.emissive = emitted;
    pbr.coatWeight = material.coatWeight;
    pbr.coatRoughness = material.coatRoughness;
    pbr.coatIOR = material.coatIOR;
    pbr.coatDarkening = material.coatDarkening;
    pbr.coatColor = material.coatColor;
    pbr.fuzzWeight = material.fuzzWeight;
    pbr.fuzzColor = material.fuzzColor;
    pbr.fuzzRoughness = material.fuzzRoughness;
    pbr.thinFilmWeight = material.thinFilmWeight;
    pbr.thinFilmThickness = material.thinFilmThickness;
    pbr.thinFilmIOR = material.thinFilmIOR;
    pbr.subsurfaceWeight = material.subsurfaceWeight;
    pbr.subsurfaceColor = material.subsurfaceColor;
    pbr.subsurfaceRadius = material.subsurfaceRadius;
    pbr.subsurfaceThickness = material.subsurfaceThickness;
    pbr.transmissionWeight = material.transmissionWeight;
    return pbr;
}

float compute_texture_lod(uint textureId, float lodBase)
{
    const uint2 dims = texture_get_dimensions_2d(textureId);
    const float resTerm = 0.5f * log2(max(float(dims.x) * float(dims.y), 1.0f));
    return max(0.0f, lodBase + resTerm);
}

public pbr_material pbr_extract_parameters_lod(gpu_material* material, float2 uv0, float lodBase)
{
    pbr_material pbr;
    pbr.albedo = material->albedo;
    pbr.metalness = material->metalness;
    pbr.roughness = material->roughness;
    pbr.ior = material->ior;

    const uint albedoTexture = material->albedoTexture;
    if (albedoTexture != 0u)
    {
        const float lod = compute_texture_lod(albedoTexture, lodBase);
        pbr.albedo *= texture_sample_2d_lod(albedoTexture, sampler_id.linear_repeat, uv0, lod).xyz;
    }

    const uint mrTexture = material->metalnessRoughnessTexture;
    if (mrTexture != 0u)
    {
        const float lod = compute_texture_lod(mrTexture, lodBase);
        const float4 mr = texture_sample_2d_lod(mrTexture, sampler_id.linear_repeat, uv0, lod);
        pbr.metalness *= mr.x;
        pbr.roughness *= mr.y;
    }

    float3 emitted = material->emissive;

    const uint emissiveTexture = material->emissiveTexture;
    if (emissiveTexture != 0u)
    {
        const float lod = compute_texture_lod(emissiveTexture, lodBase);
        emitted *= texture_sample_2d_lod(emissiveTexture, sampler_id.linear_repeat, uv0, lod).xyz;
    }

    pbr.emissive = emitted;
    pbr.coatWeight = material->coatWeight;
    pbr.coatRoughness = material->coatRoughness;
    pbr.coatIOR = material->coatIOR;
    pbr.coatDarkening = material->coatDarkening;
    pbr.coatColor = material->coatColor;
    pbr.fuzzWeight = material->fuzzWeight;
    pbr.fuzzColor = material->fuzzColor;
    pbr.fuzzRoughness = material->fuzzRoughness;
    pbr.thinFilmWeight = material->thinFilmWeight;
    pbr.thinFilmThickness = material->thinFilmThickness;
    pbr.thinFilmIOR = material->thinFilmIOR;
    pbr.subsurfaceWeight = material->subsurfaceWeight;
    pbr.subsurfaceColor = material->subsurfaceColor;
    pbr.subsurfaceRadius = material->subsurfaceRadius;
    pbr.subsurfaceThickness = material->subsurfaceThickness;
    pbr.transmissionWeight = material->transmissionWeight;
    return pbr;
}

public pbr_material pbr_extract_parameters_lod(gpu_material material, float2 uv0, float lodBase)
{
    pbr_material pbr;
    pbr.albedo = material.albedo;
    pbr.metalness = material.metalness;
    pbr.roughness = material.roughness;
    pbr.ior = material.ior;

    if (material.albedoTexture != 0u)
    {
        const float lod = compute_texture_lod(material.albedoTexture, lodBase);
        pbr.albedo *= texture_sample_2d_lod(material.albedoTexture, sampler_id.linear_repeat, uv0, lod).xyz;
    }

    if (material.metalnessRoughnessTexture != 0u)
    {
        const float lod = compute_texture_lod(material.metalnessRoughnessTexture, lodBase);
        const float4 mr = texture_sample_2d_lod(material.metalnessRoughnessTexture, sampler_id.linear_repeat, uv0, lod);
        pbr.metalness *= mr.x;
        pbr.roughness *= mr.y;
    }

    float3 emitted = material.emissive;

    if (material.emissiveTexture != 0u)
    {
        const float lod = compute_texture_lod(material.emissiveTexture, lodBase);
        emitted *= texture_sample_2d_lod(material.emissiveTexture, sampler_id.linear_repeat, uv0, lod).xyz;
    }

    pbr.emissive = emitted;
    pbr.coatWeight = material.coatWeight;
    pbr.coatRoughness = material.coatRoughness;
    pbr.coatIOR = material.coatIOR;
    pbr.coatDarkening = material.coatDarkening;
    pbr.coatColor = material.coatColor;
    pbr.fuzzWeight = material.fuzzWeight;
    pbr.fuzzColor = material.fuzzColor;
    pbr.fuzzRoughness = material.fuzzRoughness;
    pbr.thinFilmWeight = material.thinFilmWeight;
    pbr.thinFilmThickness = material.thinFilmThickness;
    pbr.thinFilmIOR = material.thinFilmIOR;
    pbr.subsurfaceWeight = material.subsurfaceWeight;
    pbr.subsurfaceColor = material.subsurfaceColor;
    pbr.subsurfaceRadius = material.subsurfaceRadius;
    pbr.subsurfaceThickness = material.subsurfaceThickness;
    pbr.transmissionWeight = material.transmissionWeight;
    return pbr;
}
