import deferred.gbuffer;
import renderer.camera;
import renderer.geometry.ray;
import renderer.instances;
import renderer.lights;
import renderer.material;
import renderer.math;
import renderer.nrd.nrd;
import renderer.quad;
import renderer.shading.pbr;
import renderer.textures;
import skybox.skybox_sample;
import skybox.skybox_utility;
import visibility.visibility_buffer;

struct skybox_settings
{
    float3 g_SkyboxMultiplier;
    uint g_SkyboxTexture;
};

[[vk::binding(0, 0)]]
ConstantBuffer<light_config> b_LightConfig;
[[vk::binding(1, 0)]]
StructuredBuffer<light_data> b_LightData;
[[vk::binding(2, 0)]]
StructuredBuffer<uint> b_ShadowMaps;
[[vk::binding(3, 0)]]
ConstantBuffer<skybox_settings> b_SkyboxSettings;

[[vk::binding(16, 0)]]
ConstantBuffer<camera_buffer> b_CameraBuffer;

[[vk::binding(12, 0), vk::image_format("rgba8")]]
RWTexture2D<float4> t_InGBuffer0;
[[vk::binding(13, 0), vk::image_format("rgb10_a2")]]
RWTexture2D<float4> t_InGBuffer1;
[[vk::binding(14, 0), vk::image_format("r11f_g11f_b10f")]]
RWTexture2D<float3> t_InGBuffer2;
[[vk::binding(17, 0), vk::image_format("rg32ui")]]
RWTexture2D<uint2> t_InVisibilityBuffer;
[[vk::binding(15, 0)]]
Texture2D<float> t_InDepthBuffer;

[[vk::binding(10, 0), vk::image_format("rgba16f")]]
RWTexture2D<float4> t_OutShadedImage;
[[vk::binding(18, 0), vk::image_format("rgba16f")]]
RWTexture2D<float4> t_OutDiffuseSSS;
[[vk::binding(19, 0)]]
StructuredBuffer<uint> b_TileList;

[[vk::binding(5, 0)]]
Texture2D<float4> t_InAmbientOcclusion;
[[vk::binding(6, 0)]]
Texture2D<float4> t_InSurfelGI;
#if USE_REFLECTIONS
[[vk::binding(7, 0)]]
Texture2D<float4> t_InReflections;
#endif

float3 sample_skybox_dir(float3 dir, float lod)
{
    const float2 uv = skybox_uv_from_ray_direction(dir);
    return texture_sample_2d_lod(b_SkyboxSettings.g_SkyboxTexture, sampler_id.linear_repeat, uv, lod).xyz *
        b_SkyboxSettings.g_SkyboxMultiplier;
}

void apply_indirect_lighting<F : pbr_features_interface>(float3 normalWS,
    float3 viewWS,
    pbr_material pbr,
    float ao,
    float3 diffuseIrradiance,
    float3 specularRadiance,
    float3 coatSpecularRadiance,
    bool hasSSS,
    inout float3 sssDiffuse,
    inout float3 reflected)
{
    const float NdotV = max(dot(normalWS, viewWS), 1e-5f);
    const float3 effectiveAlbedo =
        F.kHasCoat ? pbr_coat_darkening(pbr.albedo, pbr.coatWeight, pbr.coatIOR, pbr.coatDarkening) : pbr.albedo;
    const float3 baseF0 = lerp(float3(pbr_f0(pbr.ior)), pbr.albedo, pbr.metalness);
    const float3 F0 = F.kHasThinFilm
        ? pbr_fresnel_thin_film(NdotV, baseF0, pbr.thinFilmIOR, pbr.thinFilmThickness, pbr.thinFilmWeight)
        : baseF0;
    const float2 dfg = pbr_env_brdf_approx(pbr.roughness, NdotV);
    const float3 baseSpecWeight = pbr_env_brdf_multiscatter(F0, dfg);
    const float specAO = pbr_specular_occlusion(NdotV, ao, pbr.roughness);
    const float3 kD = saturate(1.0f - baseSpecWeight);

    pbr_material indirectPbr = pbr;
    indirectPbr.albedo = effectiveAlbedo;

    float3 indirectDiffuse = kD * ao * diffuseIrradiance * pbr_brdf_diffuse(normalWS, viewWS, normalWS, indirectPbr);
    float3 indirectSpecular = specAO * specularRadiance * baseSpecWeight;

    if (F.kHasTransmission && pbr.transmissionWeight > 0.0f)
    {
        // Transmissive glass pixels receive their refracted background in the rt_refraction pass.
        indirectDiffuse *= (1.0f - saturate(pbr.transmissionWeight));
    }

    if (F.kHasCoat && pbr.coatWeight > 0.0f)
    {
        const float coatF = pbr_fresnel_schlick(NdotV, pbr_f0(pbr.coatIOR)) * pbr.coatWeight;
        const float3 coatTint = lerp(float3(1.0f), pbr.coatColor, pbr.coatWeight);
        const float3 coatAtten = coatTint * (1.0f - coatF);
        indirectDiffuse *= coatAtten;
        indirectSpecular = indirectSpecular * coatAtten + coatSpecularRadiance * coatF;
    }

    if (F.kHasFuzz && pbr.fuzzWeight > 0.0f)
    {
        const float sheenTerm = pbr.fuzzWeight * (0.25f + 0.75f * pow5(1.0f - NdotV));
        const float sheenAtten = saturate(1.0f - pbr.fuzzWeight * 0.5f * pow5(1.0f - NdotV));
        indirectDiffuse *= sheenAtten;
        indirectSpecular = indirectSpecular * sheenAtten + ao * diffuseIrradiance * pbr.fuzzColor * sheenTerm;
    }

    if (hasSSS)
    {
        sssDiffuse += indirectDiffuse;
        reflected += indirectSpecular;
    }
    else
    {
        reflected += indirectDiffuse + indirectSpecular;
    }
}

void shade_pixel<let UseSurfelsGI : bool, F : pbr_features_interface>(uint3 groupId, uint groupIndex)
{
    const uint packedTile = b_TileList[groupId.x];
    const uint2 tileCoord = uint2(packedTile & 0xffffu, packedTile >> 16u);
    const uint2 localGroupId = quad_remap_lane_8x8(groupIndex);
    const uint2 screenPos = tileCoord * 8u + localGroupId;

    uint2 resolution;
    t_InGBuffer0.GetDimensions(resolution.x, resolution.y);

    if (screenPos.x >= resolution.x || screenPos.y >= resolution.y)
    {
        return;
    }

    float3 positionWS;
    if (!camera_reconstruct_world_position(b_CameraBuffer, t_InDepthBuffer, screenPos, resolution, positionWS))
    {
        const float2 ndc = screen_to_ndc(screenPos, resolution);
        ray cameraRay;
        cameraRay.origin = b_CameraBuffer.position;
        cameraRay.direction = camera_ray_direction(b_CameraBuffer, ndc);

        const float4 skybox = b_SkyboxSettings.g_SkyboxTexture != 0u
            ? skybox_sample_screenspace(b_SkyboxSettings.g_SkyboxTexture,
                  b_SkyboxSettings.g_SkyboxMultiplier,
                  cameraRay,
                  screenPos,
                  resolution)
            : float4(0.05f, 0.055f, 0.065f, 1.0f);

        t_OutShadedImage[screenPos] = skybox;
        t_OutDiffuseSSS[screenPos] = float4(0.0f);
        return;
    }

    gbuffer0 g0;
    gbuffer1 g1;
    gbuffer2 g2;

    gbuffer_unpack(g0, t_InGBuffer0[screenPos]);
    gbuffer_unpack(g1, t_InGBuffer1[screenPos]);
    gbuffer_unpack(g2, t_InGBuffer2[screenPos]);

    visibility_buffer_data vb;
    visibility_buffer_parse_instance_ids(t_InVisibilityBuffer[screenPos].x, vb);
    gpu_material* mat = get_instance_data_ptr(vb.instanceTableId, Materials, vb.instanceId);

    pbr_material pbr;
    pbr.albedo = g0.albedo;
    pbr.metalness = g0.metalness;
    pbr.roughness = g1.roughness;
    pbr.ior = mat->ior;
    pbr.emissive = g2.emissive;
    pbr.coatWeight = mat->coatWeight;
    pbr.coatRoughness = mat->coatRoughness;
    pbr.coatIOR = mat->coatIOR;
    pbr.coatDarkening = mat->coatDarkening;
    pbr.coatColor = mat->coatColor;
    pbr.fuzzWeight = mat->fuzzWeight;
    pbr.fuzzColor = mat->fuzzColor;
    pbr.fuzzRoughness = mat->fuzzRoughness;
    pbr.thinFilmWeight = mat->thinFilmWeight;
    pbr.thinFilmThickness = mat->thinFilmThickness;
    pbr.thinFilmIOR = mat->thinFilmIOR;
    pbr.subsurfaceWeight = mat->subsurfaceWeight;
    pbr.subsurfaceColor = mat->subsurfaceColor;
    pbr.subsurfaceRadius = mat->subsurfaceRadius;
    pbr.subsurfaceThickness = mat->subsurfaceThickness;
    pbr.transmissionWeight = mat->transmissionWeight;

    float3 reflected = float3(0.0f, 0.0f, 0.0f);
    float3 sssDiffuse = float3(0.0f, 0.0f, 0.0f);
    const bool hasSSS = F.kHasSSS && pbr.subsurfaceWeight > 0.0f;
    const float3 viewWS = normalize(b_CameraBuffer.position - positionWS);
    const float2 screenUV = (float2(screenPos) + 0.5f) / float2(resolution);

    for (uint lightIndex = 0u; lightIndex < b_LightConfig.lightsCount; ++lightIndex)
    {
        float visibility = 1.0f;
        const uint visibilityMap = b_ShadowMaps[lightIndex];

        if (visibilityMap != 0u)
        {
            visibility = nrd_sigma_unpack_shadow(
                texture_sample_2d_lod(visibilityMap, sampler_id.linear_clamp_edge, screenUV, 0.0f).r);
        }

        float3 L;
        const float3 contribution = light_contribution(b_LightData[lightIndex], positionWS, L);

        if (hasSSS)
        {
            float3 diffuseOut;
            float3 specularOut;
            pbr_brdf_split<F>(g1.normal, viewWS, L, pbr, diffuseOut, specularOut);
            // Back-lit SSS transmission approximation (light wrapping through thin wax/skin/edges).
            const float3 backH = normalize(L + g1.normal * 0.35f);
            const float backDot = pow(saturate(dot(viewWS, -backH)), 4.0f);
            const float3 backTrans =
                contribution * backDot * pbr.subsurfaceColor * (pbr.subsurfaceWeight * pbr.subsurfaceThickness * 0.6f);
            sssDiffuse += visibility * contribution * diffuseOut + backTrans;
            reflected += visibility * contribution * specularOut;
        }
        else
        {
            reflected += visibility * contribution * pbr_brdf<F>(g1.normal, viewWS, L, pbr);
        }
    }

    if (UseSurfelsGI)
    {
        const float ao =
            t_InAmbientOcclusion.SampleLevel(g_Samplers[uint(sampler_id.linear_clamp_edge)], screenUV, 0.0f).r;
        const float4 giSample =
            t_InSurfelGI.SampleLevel(g_Samplers[uint(sampler_id.linear_clamp_edge)], screenUV, 0.0f);
        const float3 giContribution = giSample.a > 0.0f ? giSample.rgb / giSample.a : float3(0.0f);

#if USE_REFLECTIONS
        const float4 reflPacked =
            t_InReflections.SampleLevel(g_Samplers[uint(sampler_id.linear_clamp_edge)], screenUV, 0.0f);
        const float3 reflRadiance = nrd_reblur_unpack_radiance_and_norm_hit_dist(reflPacked).xyz;

        // Sharp clearcoat reflections are added by rt_coat_reflections; refraction is added by rt_refraction.
        apply_indirect_lighting<
            F>(g1.normal, viewWS, pbr, ao, giContribution, reflRadiance, float3(0.0f), hasSSS, sssDiffuse, reflected);
#else
        const float3 giDiffuse = ao * giContribution * pbr_brdf_diffuse(g1.normal, viewWS, g1.normal, pbr);
        if (hasSSS)
        {
            sssDiffuse += giDiffuse;
        }
        else
        {
            reflected += giDiffuse;
        }
#endif
    }

#if USE_SKYBOX_IBL
    if (!UseSurfelsGI && b_SkyboxSettings.g_SkyboxTexture != 0u)
    {
        const float3 reflDir = reflect(-viewWS, g1.normal);
        const float3 skySpec = sample_skybox_dir(reflDir, pbr.roughness * 6.0f);
        const float3 skyIrradiance =
            lerp(sample_skybox_dir(g1.normal, 7.0f), sample_skybox_dir(float3(0.0f, 1.0f, 0.0f), 7.0f), 0.35f);
        const float3 coatSpec =
            (F.kHasCoat && pbr.coatWeight > 0.0f) ? sample_skybox_dir(reflDir, pbr.coatRoughness * 6.0f) : float3(0.0f);

        apply_indirect_lighting<
            F>(g1.normal, viewWS, pbr, 1.0f, skyIrradiance, skySpec, coatSpec, hasSSS, sssDiffuse, reflected);
    }
#endif

    if (hasSSS)
    {
        // Tint scattered diffuse by subsurface color weighted by subsurfaceWeight.
        const float3 sssTint = lerp(float3(1.0f), pbr.subsurfaceColor, saturate(pbr.subsurfaceWeight));
        t_OutDiffuseSSS[screenPos] = float4(sssDiffuse * sssTint, saturate(pbr.subsurfaceWeight));
    }
    else
    {
        t_OutDiffuseSSS[screenPos] = float4(0.0f);
    }

    t_OutShadedImage[screenPos] = float4(reflected + pbr.emissive, 1.0f);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void main_direct(uint3 groupId: SV_GroupID, uint groupIndex: SV_GroupIndex)
{
#if USE_LAYERED
    shade_pixel<false, layered_pbr_features>(groupId, groupIndex);
#else
    shade_pixel<false, standard_pbr_features>(groupId, groupIndex);
#endif
}

[shader("compute")]
[numthreads(8, 8, 1)]
void main_surfels_gi(uint3 groupId: SV_GroupID, uint groupIndex: SV_GroupIndex)
{
#if USE_LAYERED
    shade_pixel<true, layered_pbr_features>(groupId, groupIndex);
#else
    shade_pixel<true, standard_pbr_features>(groupId, groupIndex);
#endif
}
