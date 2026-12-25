module material;

import oblo_gen;
import renderer.instances;

public struct gpu_material
{
    public float3 albedo;
    public uint albedoTexture;
    public float metalness;
    public float roughness;
    public uint metalnessRoughnessTexture;
    public uint normalMapTexture;
    public float ior;
    public float alphaCutoff;
    public float coatWeight;
    public float coatRoughness;
    public float3 emissive;
    public uint emissiveTexture;
    public float coatIOR;
    public float coatDarkening;
    public uint _padding[2];
};

public static const instance_slot<gpu_material> Materials = { oblo.gen.i_MaterialBuffer };
