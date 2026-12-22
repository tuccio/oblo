module gbuffer;

public struct gbuffer0
{
    public float3 position;
    public float roughness;
};

public struct gbuffer1
{
    public float3 normal;
};

public struct gbuffer2
{
    public float3 albedo;
    public float metalness;
};

public struct gbuffer3
{
    public float3 emissive;
    public float ior;
};

public float4 gbuffer_pack(gbuffer0 g)
{
    return float4(g.position, g.roughness);
}

public float4 gbuffer_pack(gbuffer1 g)
{
    return float4(g.normal, 0.0f);
}

public float4 gbuffer_pack(gbuffer2 g)
{
    return float4(g.albedo, g.metalness);
}

public float4 gbuffer_pack(gbuffer3 g)
{
    return float4(g.emissive, g.ior);
}

public void gbuffer_unpack(out gbuffer0 g, float4 t)
{
    g.position = t.xyz;
    g.roughness = t.w;
}

public void gbuffer_unpack(out gbuffer1 g, float4 t)
{
    g.normal = t.xyz;
}

public void gbuffer_unpack(out gbuffer2 g, float4 t)
{
    g.albedo = t.xyz;
    g.metalness = t.w;
}

public void gbuffer_unpack(out gbuffer3 g, float4 t)
{
    g.emissive = t.xyz;
    g.ior = t.w;
}
