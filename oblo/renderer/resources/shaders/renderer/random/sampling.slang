module sampling;

import renderer.constants;
import renderer.math;

/// Samples a disk of given radius.
public float2 random_sample_uniform_disk(float radius, float2 u)
{
    const float2 offset = 2.0f * u - float2(1.0f, 1.0f);

    if (offset.x == 0.0f && offset.y == 0.0f)
    {
        return float2(0.0f, 0.0f);
    }

    float theta;
    float r;

    if (abs(offset.x) > abs(offset.y))
    {
        r = offset.x;
        theta = 0.25f * FLOAT_PI * (offset.y / offset.x);
    }
    else
    {
        r = offset.y;
        theta = 0.5f * FLOAT_PI - 0.25f * FLOAT_PI * (offset.x / offset.y);
    }

    return r * radius * float2(cos(theta), sin(theta));
}

/// Samples a disk of given radius oriented with the given normal.
public float3 random_sample_uniform_disk(float radius, float3 N, float2 u)
{
    const float2 disk = random_sample_uniform_disk(radius, u);

    float3 T = cross(N, pick_orthogonal(N));
    const float3 B = cross(T, N);
    T = cross(B, N);

    return T * disk.x + B * disk.y;
}

/// Samples a cosine-weighted hemisphere oriented with the given normal.
public float3 random_sample_cosine_hemisphere(float3 N, float2 u)
{
    const float2 d = random_sample_uniform_disk(1.0f, u);
    const float z = sqrt(max(0.0f, 1.0f - d.x * d.x - d.y * d.y));

    float3 T = cross(N, pick_orthogonal(N));
    const float3 B = cross(T, N);
    T = cross(B, N);

    return T * d.x + B * d.y + N * z;
}

/// Samples a GGX visible microfacet normal (Heitz 2018) in world space.
public float3 random_sample_ggx_vndf_normal(float3 N, float3 V, float roughness, float2 u)
{
    const float alpha = max(roughness * roughness, 1e-3f);

    float3 T = normalize(cross(N, pick_orthogonal(N)));
    const float3 B = normalize(cross(N, T));

    // Transform view vector to local tangent space (N = +Z)
    const float3 Ve = float3(dot(V, T), dot(V, B), dot(V, N));

    // Section 3.2: transform view direction to hemisphere configuration
    const float3 Vh = normalize(float3(alpha * Ve.x, alpha * Ve.y, max(Ve.z, 1e-5f)));

    // Section 4.1: orthonormal basis (with special case if cross product is zero)
    const float lensq = Vh.x * Vh.x + Vh.y * Vh.y;
    const float3 T1 = lensq > 0.0f ? float3(-Vh.y, Vh.x, 0.0f) * rsqrt(lensq) : float3(1.0f, 0.0f, 0.0f);
    const float3 T2 = cross(Vh, T1);

    // Section 4.2: parameterization of the projected area
    const float r = sqrt(u.x);
    const float phi = 2.0f * FLOAT_PI * u.y;
    const float t1 = r * cos(phi);
    float t2 = r * sin(phi);
    const float s = 0.5f * (1.0f + Vh.z);
    t2 = (1.0f - s) * sqrt(max(0.0f, 1.0f - t1 * t1)) + s * t2;

    // Section 4.3: reprojection onto hemisphere
    const float3 Nh = t1 * T1 + t2 * T2 + sqrt(max(0.0f, 1.0f - t1 * t1 - t2 * t2)) * Vh;

    // Section 3.4: transform normal back to ellipsoid configuration
    const float3 Ne = normalize(float3(alpha * Nh.x, alpha * Nh.y, max(0.0f, Nh.z)));

    return normalize(T * Ne.x + B * Ne.y + N * Ne.z);
}
