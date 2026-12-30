module pathtracing;

public struct pathtracing_payload
{
    public float3 diffRadiance;
    public float3 specRadiance;
    public float3 throughput;

    public float3 primaryAlbedo;
    public float3 primaryEmissive;
    public float3 primaryPositionWS;
    public float3 primaryNormalWS;
    public float primaryRoughness;
    public bool primaryHit;
    public bool primaryIsSpecular;

    public float3 origin;
    public float3 direction;

    public float diffHitDistance;
    public float specHitDistance;
    public float coneWidth;
    public float coneSpreadAngle;
    public uint depth;
    public uint opaqueBounces;
    public uint seed;

    public bool done;
};

public struct shadow_payload
{
    public bool isShadowed;
};
