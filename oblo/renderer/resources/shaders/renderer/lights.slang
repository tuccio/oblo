#pragma once

// Matches light_type enum in the engine (macros so preprocessor #if works)
#define OBLO_LIGHT_TYPE_POINT 0
#define OBLO_LIGHT_TYPE_SPOT 1
#define OBLO_LIGHT_TYPE_DIRECTIONAL 2

public static const uint OBLO_LIGHT_FLAG_SHADOW_CASTER = 1u << 0;
public static const uint OBLO_LIGHT_FLAG_SHADOW_HARD_SHADOWS = 1u << 1;

public struct light_data
{
    public float3 position;
    public float invSqrRadius;
    public float3 direction;
    public uint type;
    public float3 intensity;
    public float lightAngleScale;
    public float lightAngleOffset;
    public float shadowBias;
    public float shadowPunctualRadius;
    public uint flags;
};

public struct light_config
{
    public uint lightsCount;
};

public float light_smooth_distance_attenuation(float sqrDistance, float invSqrRadius)
{
    const float factor = sqrDistance * invSqrRadius;
    const float smoothFactor = saturate(1.0f - factor * factor);
    return smoothFactor * smoothFactor;
}

public float light_distance_attenuation(float3 unnormalizedLightVector, float invSqrRadius)
{
    const float bias = 0.01f;
    const float bias2 = bias * bias;

    const float sqrDistance = dot(unnormalizedLightVector, unnormalizedLightVector);
    const float attenuation = 1.0f / max(sqrDistance, bias2);

    return attenuation * light_smooth_distance_attenuation(sqrDistance, invSqrRadius);
}

public float light_angle_attenuation(
    float3 lightDirection, float3 normalizedLightVector, float lightAngleScale, float lightAngleOffset)
{
    const float cd = dot(lightDirection, normalizedLightVector);
    const float attenuation = saturate(cd * lightAngleScale + lightAngleOffset);
    return attenuation * attenuation;
}

public float3 light_contribution(light_data light, float3 positionWS, out float3 L)
{
    float attenuation = 1.0f;

    if (light.type == OBLO_LIGHT_TYPE_DIRECTIONAL)
    {
        L = -light.direction;
    }
    else
    {
        const float3 unnormalizedLightVector = light.position - positionWS;
        L = normalize(unnormalizedLightVector);
        attenuation = light_distance_attenuation(unnormalizedLightVector, light.invSqrRadius);
        attenuation *= light_angle_attenuation(light.direction, L, light.lightAngleScale, light.lightAngleOffset);
    }

    return attenuation * light.intensity;
}
