module volumes;

public struct padded_aabb
{
    public float3 min;
    public float _padding0;
    public float3 max;
    public float _padding1;
};

public struct aabb
{
    public float3 min;
    public float3 max;
};

// Represents a plane equation in the form: dot(normal, v) + offset = 0
public struct plane
{
    public float3 normal;
    public float offset;
};

public struct frustum
{
    public plane planes[6];
};

public plane make_plane(float3 p1, float3 p2, float3 p3)
{
    const float3 v12 = p2 - p1;
    const float3 v13 = p3 - p1;

    plane r;
    r.normal = normalize(cross(v12, v13));
    r.offset = -dot(r.normal, p1);
    return r;
}
