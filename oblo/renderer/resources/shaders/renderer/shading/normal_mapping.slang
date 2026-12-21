module normal_mapping;

import renderer.textures;

public float3 normal_map_apply(float4 sampledNormal, float3 T, float3 B, float3 N, float3x3 normalMatrix)
{
    const float2 normalXY = 2.0f * sampledNormal.xy - 1.0f;
    const float normalZ = sqrt(max(0.0f, 1.0f - dot(normalXY, normalXY)));
    const float3 normalTS = float3(normalXY, normalZ);

    // GLSL mat3(T, B, N) * normalTS == T * normalTS.x + B * normalTS.y + N * normalTS.z
    const float3 mappedMS = T * normalTS.x + B * normalTS.y + N * normalTS.z;
    return normalize(mul(normalMatrix, mappedMS));
}

public float4 normal_map_sample_grad(uint textureId, float2 uv0, float2 uv0DDX, float2 uv0DDY)
{
    return texture_sample_2d_grad(textureId, OBLO_SAMPLER_LINEAR_REPEAT, uv0, uv0DDX, uv0DDY);
}
