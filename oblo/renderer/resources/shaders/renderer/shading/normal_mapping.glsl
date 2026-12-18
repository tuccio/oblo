#ifndef OBLO_INCLUDE_RENDERER_SHADING_NORMAL_MAPPING
#define OBLO_INCLUDE_RENDERER_SHADING_NORMAL_MAPPING

#include <renderer/textures>

vec3 normal_map_apply(in vec4 sampledNormal, in vec3 T, in vec3 B, in vec3 N, in mat3 normalMatrix)
{
    const vec2 normalXY = 2.f * sampledNormal.xy - 1.f;
    const float normalZ = sqrt(max(0.f, 1.f - dot(normalXY, normalXY)));
    const vec3 normalTS = vec3(normalXY, normalZ);

    const mat3 TBN = mat3(T, B, N);

    return normalize(normalMatrix * (TBN * normalTS));
}

vec4 normal_map_sample_grad(in uint texture, in vec2 uv0, in vec2 uv0DDX, in vec2 uv0DDY)
{
    return texture_sample_2d_grad(texture, OBLO_SAMPLER_LINEAR_REPEAT, uv0, uv0DDX, uv0DDY);
}

#endif