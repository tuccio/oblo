module pbr_utility;

import renderer.material;
import renderer.shading.pbr;
import renderer.textures;

public pbr_material pbr_extract_parameters(gpu_material material, float2 uv0, float2 uv0DDX, float2 uv0DDY)
{
    pbr_material pbr;
    pbr.albedo = material.albedo;
    pbr.metalness = material.metalness;
    pbr.roughness = material.roughness;
    pbr.ior = material.ior;

    if (material.albedoTexture != 0u)
    {
        pbr.albedo *= texture_sample_2d_grad(material.albedoTexture, OBLO_SAMPLER_ANISOTROPIC, uv0, uv0DDX, uv0DDY).xyz;
    }

    if (material.metalnessRoughnessTexture != 0u)
    {
        const float4 mr =
            texture_sample_2d_grad(material.metalnessRoughnessTexture, OBLO_SAMPLER_ANISOTROPIC, uv0, uv0DDX, uv0DDY);
        pbr.metalness *= mr.x;
        pbr.roughness *= mr.y;
    }

    float3 emitted = material.emissive;

    if (material.emissiveTexture != 0u)
    {
        emitted *= texture_sample_2d_grad(material.emissiveTexture, OBLO_SAMPLER_ANISOTROPIC, uv0, uv0DDX, uv0DDY).xyz;
    }

    pbr.emissive = emitted;
    return pbr;
}
