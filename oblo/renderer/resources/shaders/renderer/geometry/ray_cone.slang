module ray_cone;

import renderer.camera;

public struct ray_cone
{
    public float width;
    public float spreadAngle;
};

public ray_cone ray_cone_primary(camera_buffer camera, uint2 launchSize)
{
    // Derive pixel angular spread directly from invProjection at NDC (0,0) and (0, 2/h)
    const float pixelAngle = atan(2.0f * abs(camera.invProjection[1][1]) / float(max(launchSize.y, 1u)));

    ray_cone cone;
    cone.width = 0.0f;
    cone.spreadAngle = pixelAngle;
    return cone;
}

public ray_cone ray_cone_propagate(ray_cone cone, float hitT)
{
    ray_cone next;
    next.width = cone.width + cone.spreadAngle * hitT;
    next.spreadAngle = cone.spreadAngle;
    return next;
}

public ray_cone ray_cone_bounce(ray_cone cone, float hitT, float surfaceSpreadAngle)
{
    ray_cone next;
    next.width = cone.width + cone.spreadAngle * hitT;
    next.spreadAngle = cone.spreadAngle + surfaceSpreadAngle;
    return next;
}

// Returns the texture-resolution-independent base LOD term.
// Add 0.5 * log2(texWidth * texHeight) per texture before sampling.
public float ray_cone_compute_lod_base(ray_cone coneAtHit,
    float3 rayDirWS,
    float3 normalWS,
    float3 p0WS,
    float3 p1WS,
    float3 p2WS,
    float2 uv0,
    float2 uv1,
    float2 uv2)
{
    const float pa = length(cross(p1WS - p0WS, p2WS - p0WS));
    const float2 dUV1 = uv1 - uv0;
    const float2 dUV2 = uv2 - uv0;
    const float ta = abs(dUV1.x * dUV2.y - dUV1.y * dUV2.x);

    if (pa <= 1e-12f || ta <= 1e-12f)
    {
        return 0.0f;
    }

    const float triLod = 0.5f * log2(ta / pa);
    const float cosTheta = max(abs(dot(normalWS, rayDirWS)), 0.1f);
    const float coneTerm = log2(max(abs(coneAtHit.width), 1e-6f) / cosTheta);

    return triLod + coneTerm;
}
