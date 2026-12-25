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
    public float3 coatColor;
    public float coatIOR;
    public float3 fuzzColor;
    public float coatDarkening;
    public float fuzzWeight;
    public float fuzzRoughness;
    public float thinFilmWeight;
    public float thinFilmThickness;
    public float3 subsurfaceColor;
    public float thinFilmIOR;
    public float subsurfaceWeight;
    public float subsurfaceRadius;
    public float subsurfaceThickness;
    public float transmissionWeight;
};

public static const instance_slot<gpu_material> Materials = { oblo.gen.i_MaterialBuffer };
