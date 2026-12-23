module pathtracing;

public struct pathtracing_payload
{
    public float3 radiance;
    public float3 throughput;

    public float3 primaryAlbedo;
    public float3 primaryEmissive;
    public float3 primaryPositionWS;
    public float3 primaryNormalWS;
    public float primaryRoughness;
    public bool primaryHit;

    public float3 origin;
    public float3 direction;

    public float hitDistance;
    public float coneWidth;
    public float coneSpreadAngle;
    public uint depth;
    public uint seed;

    public bool done;
};

public struct shadow_payload
{
    public bool isShadowed;
};
