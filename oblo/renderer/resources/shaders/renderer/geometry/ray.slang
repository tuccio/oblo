module ray;

public struct geo_triangle
{
    public float3 v[3];
};

public struct ray
{
    public float3 origin;
    public float3 direction;
};

public bool distance_from_triangle_plane(ray r, geo_triangle tri, out float outDistance)
{
    const float Epsilon = 0.0000001f;

    const float3 v0v1 = tri.v[1] - tri.v[0];
    const float3 v0v2 = tri.v[2] - tri.v[0];

    const float3 h = cross(r.direction, v0v2);
    const float det = dot(v0v1, h);

    if (det > -Epsilon && det < Epsilon)
    {
        outDistance = 0.0f;
        return false;
    }

    const float invDet = 1.0f / det;
    const float3 s = r.origin - tri.v[0];
    const float3 q = cross(s, v0v1);

    outDistance = invDet * dot(v0v2, q);
    return true;
}

public float3 ray_point_at(ray r, float t)
{
    return r.origin + r.direction * t;
}
