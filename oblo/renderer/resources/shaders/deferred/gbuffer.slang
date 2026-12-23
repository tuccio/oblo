module gbuffer;

import renderer.nrd.nrd;

public struct gbuffer0
{
    public float3 albedo;
    public float metalness;
};

public struct gbuffer1
{
    public float3 normal;
    public float roughness;
};

public struct gbuffer2
{
    public float3 emissive;
    public float ior;
};

public float4 gbuffer_pack(gbuffer0 g)
{
    return float4(g.albedo, g.metalness);
}

public float4 gbuffer_pack(gbuffer1 g)
{
    return nrd_pack_normal_and_roughness(g.normal, g.roughness, NRD_MATERIAL_ID_PBR_OPAQUE);
}

public float4 gbuffer_pack(gbuffer2 g)
{
    return float4(g.emissive, g.ior);
}

public void gbuffer_unpack(out gbuffer0 g, float4 t)
{
    g.albedo = t.xyz;
    g.metalness = t.w;
}

public void gbuffer_unpack(out gbuffer1 g, float4 t)
{
    const float4 unpacked = nrd_unpack_normal_and_roughness(t);
    g.normal = unpacked.xyz;
    g.roughness = unpacked.w;
}

public void gbuffer_unpack(out gbuffer2 g, float4 t)
{
    g.emissive = t.xyz;
    g.ior = t.w;
}
