#include <oblo/renderer/templates/graph_templates.hpp>

#include <oblo/core/array_size.hpp>
#include <oblo/core/iterator/enum_range.hpp>
#include <oblo/renderer/data/blur_configs.hpp>
#include <oblo/renderer/graph/frame_graph_registry.hpp>
#include <oblo/renderer/nodes/ao/nrd_reblur_ao.hpp>
#include <oblo/renderer/nodes/ao/rtao.hpp>
#include <oblo/renderer/nodes/debug/raytracing_debug.hpp>
#include <oblo/renderer/nodes/drawing/draw_call_generator.hpp>
#include <oblo/renderer/nodes/drawing/frustum_culling.hpp>
#include <oblo/renderer/nodes/fog/volumetric_fog.hpp>
#include <oblo/renderer/nodes/particles/particle_fog_inject.hpp>
#include <oblo/renderer/nodes/particles/particle_render.hpp>
#include <oblo/renderer/nodes/particles/particle_simulate.hpp>
#include <oblo/renderer/nodes/pathtracing/nrd_reblur_pathtracing.hpp>
#include <oblo/renderer/nodes/pathtracing/pathtracing.hpp>
#include <oblo/renderer/nodes/postprocess/blur_nodes.hpp>
#include <oblo/renderer/nodes/postprocess/selection_outline.hpp>
#include <oblo/renderer/nodes/postprocess/tone_mapping_node.hpp>
#include <oblo/renderer/nodes/preview/asset_preview_setup.hpp>
#include <oblo/renderer/nodes/providers/ecs_entity_set_provider.hpp>
#include <oblo/renderer/nodes/providers/environment_provider.hpp>
#include <oblo/renderer/nodes/providers/instance_table_node.hpp>
#include <oblo/renderer/nodes/providers/light_provider.hpp>
#include <oblo/renderer/nodes/providers/render_world_provider.hpp>
#include <oblo/renderer/nodes/providers/scene_tlas_node.hpp>
#include <oblo/renderer/nodes/providers/view_buffers_node.hpp>
#include <oblo/renderer/nodes/providers/view_light_data_provider.hpp>
#include <oblo/renderer/nodes/reflections/nrd_reblur_specular.hpp>
#include <oblo/renderer/nodes/reflections/rt_coat_reflections.hpp>
#include <oblo/renderer/nodes/reflections/rt_reflections.hpp>
#include <oblo/renderer/nodes/reflections/rt_refraction.hpp>
#include <oblo/renderer/nodes/shadows/nrd_gbuffer_prep.hpp>
#include <oblo/renderer/nodes/shadows/nrd_sigma_shadow.hpp>
#include <oblo/renderer/nodes/shadows/raytraced_shadows.hpp>
#include <oblo/renderer/nodes/shadows/shadow_output.hpp>
#include <oblo/renderer/nodes/sss/separable_sss.hpp>
#include <oblo/renderer/nodes/surfels/surfel_debug.hpp>
#include <oblo/renderer/nodes/surfels/surfel_gi.hpp>
#include <oblo/renderer/nodes/surfels/surfel_management.hpp>
#include <oblo/renderer/nodes/utility/entity_picking.hpp>
#include <oblo/renderer/nodes/visibility/material_classify.hpp>
#include <oblo/renderer/nodes/visibility/visibility_extra_buffers.hpp>
#include <oblo/renderer/nodes/visibility/visibility_lighting.hpp>
#include <oblo/renderer/nodes/visibility/visibility_pass.hpp>

namespace oblo
{
    struct optional_texture_override
    {
        pin::texture inDefault;
        pin::texture inOverride;
        pin::texture outTexture;

        void build(const frame_graph_build_context& ctx)
        {
            const bool hasOverride = ctx.has_source(inOverride);
            const pin::texture source = hasOverride ? inOverride : inDefault;
            ctx.reroute(source, outTexture);
        }
    };

    struct exposure_provider
    {
        pin::data<f32> inExposure;
    };
}

namespace oblo::main_view
{
    frame_graph_template create(const frame_graph_registry& registry, const config& cfg)
    {
        frame_graph_template graph;

        graph.init(registry);

        const auto viewBuffers = graph.add_node<view_buffers_node>();
        const auto viewLightData = graph.add_node<view_light_data_provider>();
        const auto renderWorldData = graph.add_node<render_world_provider>();
        const auto visibilityPass = graph.add_node<visibility_pass>();
        const auto visibilityGBuffer = graph.add_node<visibility_gbuffer>();
        const auto extraBuffersNode = graph.add_node<visibility_extra_buffers>();
        const auto deferredLighting = graph.add_node<deferred_lighting>();
        const auto visibilityDebug = graph.add_node<visibility_debug>();
        const auto nrdGBufferPrep = graph.add_node<nrd_gbuffer_prep>();

        // Hacky view buffers node
        graph.make_input(viewBuffers, &view_buffers_node::inResolution, InResolution);
        graph.make_input(viewBuffers, &view_buffers_node::inCameraData, InCamera);
        graph.make_input(viewBuffers, &view_buffers_node::inTimeData, InTime);
        graph.make_input(viewBuffers, &view_buffers_node::inInstanceTables, InInstanceTables);
        graph.make_input(viewBuffers, &view_buffers_node::inInstanceBuffers, InInstanceBuffers);
        graph.make_input(viewBuffers, &view_buffers_node::inSceneTlas, InSceneTlas);
        graph.make_input(viewBuffers, &view_buffers_node::inMeshDatabase, InMeshDatabase);
        graph.make_input(viewBuffers, &view_buffers_node::inMeshDatabase, InMeshDatabase);

        // View light data node
        graph.make_input(viewLightData, &view_light_data_provider::inLights, InLights);
        graph.make_input(viewLightData, &view_light_data_provider::inLightConfig, InLightConfig);
        graph.make_input(viewLightData, &view_light_data_provider::inLightBuffer, InLightBuffer);
        graph.make_input(viewLightData, &view_light_data_provider::inSkyboxSettingsBuffer, InSkyboxSettingsBuffer);
        graph.make_input(viewLightData, &view_light_data_provider::inFogSettings, InFogSettings);
        graph.make_input(viewLightData, &view_light_data_provider::inFogSettingsBuffer, InFogSettingsBuffer);
        graph.make_input(viewLightData, &view_light_data_provider::inFogVolumesBuffer, InFogVolumesBuffer);

        graph.make_output(viewBuffers, &view_buffers_node::inResolution, OutResolution);
        graph.make_output(viewBuffers, &view_buffers_node::inCameraData, OutCamera);
        graph.make_output(viewBuffers, &view_buffers_node::outCameraBuffer, OutCameraBuffer);
        graph.make_output(viewBuffers, &view_buffers_node::outCameraDataSink, OutCameraDataSink);

        // Render world node
        graph.make_input(renderWorldData, &render_world_provider::inOutRenderWorld, InRenderWorld);

        // Visibility pass outputs, useful for other graphs (e.g shadows)
        graph.make_input(visibilityPass, &visibility_pass::inEntitySetBuffer, InEcsEntitySetBuffer);

        graph.make_output(visibilityPass, &visibility_pass::outVisibilityBuffer, OutVisibilityBuffer);
        graph.make_output(visibilityPass, &visibility_pass::outDepthBuffer, OutDepthBuffer);
        graph.make_output(visibilityPass, &visibility_pass::outLastFrameDepthBuffer, OutLastFrameDepthBuffer);

        graph.connect(renderWorldData,
            &render_world_provider::inOutRenderWorld,
            visibilityPass,
            &visibility_pass::inRenderWorld);
        graph.connect(visibilityPass,
            &visibility_pass::outDepthBuffer,
            nrdGBufferPrep,
            &nrd_gbuffer_prep::inDepthBuffer);
        graph.connect(visibilityGBuffer,
            &visibility_gbuffer::outGBuffer1,
            nrdGBufferPrep,
            &nrd_gbuffer_prep::inGBuffer1);
        graph.connect(visibilityPass,
            &visibility_pass::outVisibilityBuffer,
            nrdGBufferPrep,
            &nrd_gbuffer_prep::inVisibilityBuffer);
        graph.connect(viewBuffers,
            &view_buffers_node::inInstanceTables,
            nrdGBufferPrep,
            &nrd_gbuffer_prep::inInstanceTables);
        graph.connect(viewBuffers,
            &view_buffers_node::inInstanceBuffers,
            nrdGBufferPrep,
            &nrd_gbuffer_prep::inInstanceBuffers);
        graph.connect(extraBuffersNode,
            &visibility_extra_buffers::outMotionVectors,
            nrdGBufferPrep,
            &nrd_gbuffer_prep::inMotionVectors);
        graph.connect(viewBuffers,
            &view_buffers_node::outCameraBuffer,
            nrdGBufferPrep,
            &nrd_gbuffer_prep::inCameraBuffer);
        graph.bind(nrdGBufferPrep, &nrd_gbuffer_prep::inHalfRes, true);
        graph.make_input(nrdGBufferPrep, &nrd_gbuffer_prep::inHalfRes, InNrdHalfRes);

        graph.make_output(nrdGBufferPrep, &nrd_gbuffer_prep::outViewZ, OutNrdViewZ);
        graph.make_output(nrdGBufferPrep, &nrd_gbuffer_prep::outNormalRoughness, OutNrdNormalRoughness);
        graph.make_output(nrdGBufferPrep, &nrd_gbuffer_prep::outHalfViewZ, OutNrdHalfViewZ);
        graph.make_output(nrdGBufferPrep, &nrd_gbuffer_prep::outHalfNormalRoughness, OutNrdHalfNormalRoughness);
        graph.make_output(nrdGBufferPrep, &nrd_gbuffer_prep::outHalfMotionVectors, OutNrdHalfMotionVectors);

        // Visibility shading inputs
        graph.make_input(deferredLighting, &deferred_lighting::inShadowSink, InShadowSink);

        graph.make_input(visibilityDebug, &visibility_debug::inDebugMode, InDebugMode);

        // Connect view buffers to visibility pass
        graph.connect(viewBuffers, &view_buffers_node::inResolution, visibilityPass, &visibility_pass::inResolution);

        graph.connect(viewBuffers,
            &view_buffers_node::outCameraBuffer,
            visibilityPass,
            &visibility_pass::inCameraBuffer);

        graph.connect(viewBuffers,
            &view_buffers_node::inInstanceTables,
            visibilityPass,
            &visibility_pass::inInstanceTables);

        graph.connect(viewBuffers,
            &view_buffers_node::inInstanceBuffers,
            visibilityPass,
            &visibility_pass::inInstanceBuffers);

        graph.connect(viewBuffers,
            &view_buffers_node::inMeshDatabase,
            visibilityPass,
            &visibility_pass::inMeshDatabase);

        // Connect inputs to visibility lighting
        const auto connectShadingPass = [&]<typename T>(frame_graph_template_vertex_handle shadingPass, h32<T>)
        {
            graph.connect(viewBuffers, &view_buffers_node::outCameraBuffer, shadingPass, &T::inCameraBuffer);
            graph.connect(viewBuffers, &view_buffers_node::inResolution, shadingPass, &T::inResolution);

            if constexpr (requires { &T::inInstanceTables; })
            {
                graph.connect(viewBuffers, &view_buffers_node::inInstanceTables, shadingPass, &T::inInstanceTables);
            }

            if constexpr (requires { &T::inInstanceBuffers; })
            {
                graph.connect(viewBuffers, &view_buffers_node::inInstanceBuffers, shadingPass, &T::inInstanceBuffers);
            }

            if constexpr (requires { &T::inSceneTlas; })
            {
                graph.connect(viewBuffers, &view_buffers_node::inSceneTlas, shadingPass, &T::inSceneTlas);
            }

            if constexpr (requires { &T::inMeshDatabase; })
            {
                graph.connect(viewBuffers, &view_buffers_node::inMeshDatabase, shadingPass, &T::inMeshDatabase);
            }

            if constexpr (requires { &T::inLights; })
            {
                graph.connect(viewLightData, &view_light_data_provider::inLights, shadingPass, &T::inLights);
            }

            if constexpr (requires { &T::inLightConfig; })
            {
                graph.connect(viewLightData, &view_light_data_provider::inLightConfig, shadingPass, &T::inLightConfig);
            }

            if constexpr (requires { &T::inLightBuffer; })
            {
                graph.connect(viewLightData, &view_light_data_provider::inLightBuffer, shadingPass, &T::inLightBuffer);
            }

            if constexpr (requires { &T::inSkyboxSettingsBuffer; })
            {
                graph.connect(viewLightData,
                    &view_light_data_provider::inSkyboxSettingsBuffer,
                    shadingPass,
                    &T::inSkyboxSettingsBuffer);
            }

            if constexpr (requires { &T::inFogSettingsBuffer; })
            {
                graph.connect(viewLightData,
                    &view_light_data_provider::inFogSettingsBuffer,
                    shadingPass,
                    &T::inFogSettingsBuffer);
            }

            if constexpr (requires { &T::inTimeBuffer; })
            {
                graph.connect(viewBuffers, &view_buffers_node::outTimeBuffer, shadingPass, &T::inTimeBuffer);
            }
        };

        const auto connectVisibilityShadingPass =
            [&]<typename T>(frame_graph_template_vertex_handle shadingPass, h32<T> h)
        {
            connectShadingPass(shadingPass, h);

            // Connect visibility buffer
            graph.connect(visibilityPass, &visibility_pass::outVisibilityBuffer, shadingPass, &T::inVisibilityBuffer);
        };

        graph.connect(visibilityPass,
            &visibility_pass::inEntitySetBuffer,
            visibilityGBuffer,
            &visibility_gbuffer::inEntitySetBuffer);

        connectVisibilityShadingPass(visibilityGBuffer, h32<visibility_gbuffer>{});
        connectVisibilityShadingPass(visibilityDebug, h32<visibility_debug>{});

        // Connect visibility_gbuffer to deferred_lighting (Standard + Layered indirect tile passes)
        const auto materialClassify = graph.add_node<material_classify>();
        graph.connect(viewBuffers,
            &view_buffers_node::inResolution,
            materialClassify,
            &material_classify::inResolution);
        graph.connect(viewBuffers,
            &view_buffers_node::inInstanceTables,
            materialClassify,
            &material_classify::inInstanceTables);
        graph.connect(viewBuffers,
            &view_buffers_node::inInstanceBuffers,
            materialClassify,
            &material_classify::inInstanceBuffers);
        graph.connect(visibilityPass,
            &visibility_pass::outVisibilityBuffer,
            materialClassify,
            &material_classify::inVisibilityBuffer);

        connectVisibilityShadingPass(deferredLighting, h32<deferred_lighting>{});
        graph.bind(deferredLighting, &deferred_lighting::inLayered, false);
        graph.connect(materialClassify,
            &material_classify::outStandardTiles,
            deferredLighting,
            &deferred_lighting::inTileList);
        graph.connect(materialClassify,
            &material_classify::outIndirectArgs,
            deferredLighting,
            &deferred_lighting::inIndirectArgs);

        graph.connect(visibilityGBuffer,
            &visibility_gbuffer::outGBuffer0,
            deferredLighting,
            &deferred_lighting::inGBuffer0);

        graph.connect(visibilityGBuffer,
            &visibility_gbuffer::outGBuffer1,
            deferredLighting,
            &deferred_lighting::inGBuffer1);

        graph.connect(visibilityGBuffer,
            &visibility_gbuffer::outGBuffer2,
            deferredLighting,
            &deferred_lighting::inGBuffer2);

        graph.connect(visibilityPass,
            &visibility_pass::outDepthBuffer,
            deferredLighting,
            &deferred_lighting::inDepthBuffer);

        const auto deferredLightingLayered = graph.add_node<deferred_lighting>();
        connectVisibilityShadingPass(deferredLightingLayered, h32<deferred_lighting>{});
        graph.bind(deferredLightingLayered, &deferred_lighting::inLayered, true);
        graph.connect(deferredLighting,
            &deferred_lighting::inShadowSink,
            deferredLightingLayered,
            &deferred_lighting::inShadowSink);
        graph.connect(materialClassify,
            &material_classify::outLayeredTiles,
            deferredLightingLayered,
            &deferred_lighting::inTileList);
        graph.connect(materialClassify,
            &material_classify::outIndirectArgs,
            deferredLightingLayered,
            &deferred_lighting::inIndirectArgs);
        graph.connect(visibilityGBuffer,
            &visibility_gbuffer::outGBuffer0,
            deferredLightingLayered,
            &deferred_lighting::inGBuffer0);
        graph.connect(visibilityGBuffer,
            &visibility_gbuffer::outGBuffer1,
            deferredLightingLayered,
            &deferred_lighting::inGBuffer1);
        graph.connect(visibilityGBuffer,
            &visibility_gbuffer::outGBuffer2,
            deferredLightingLayered,
            &deferred_lighting::inGBuffer2);
        graph.connect(visibilityPass,
            &visibility_pass::outDepthBuffer,
            deferredLightingLayered,
            &deferred_lighting::inDepthBuffer);
        graph.connect(deferredLighting,
            &deferred_lighting::outShadedImage,
            deferredLightingLayered,
            &deferred_lighting::inShadedImage);
        graph.connect(deferredLighting,
            &deferred_lighting::outDiffuseSSS,
            deferredLightingLayered,
            &deferred_lighting::inDiffuseSSS);

        // Separable Subsurface Scattering (Horizontal + Vertical, indirect over SSS tiles, V is in-place)
        const auto sssHoriz = graph.add_node<separable_sss>();
        connectVisibilityShadingPass(sssHoriz, h32<separable_sss>{});
        graph.bind(sssHoriz, &separable_sss::inHorizontal, true);
        graph.bind(sssHoriz, &separable_sss::inEnabled, true);
        graph.make_input(sssHoriz, &separable_sss::inEnabled, InSSSEnabled);
        graph.connect(materialClassify, &material_classify::outSSSTiles, sssHoriz, &separable_sss::inTileList);
        graph.connect(materialClassify, &material_classify::outIndirectArgs, sssHoriz, &separable_sss::inIndirectArgs);
        graph.connect(visibilityPass, &visibility_pass::outDepthBuffer, sssHoriz, &separable_sss::inDepthBuffer);
        graph.connect(deferredLightingLayered,
            &deferred_lighting::outDiffuseSSS,
            sssHoriz,
            &separable_sss::inDiffuseSSS);

        const auto sssVert = graph.add_node<separable_sss>();
        connectVisibilityShadingPass(sssVert, h32<separable_sss>{});
        graph.bind(sssVert, &separable_sss::inHorizontal, false);
        graph.connect(sssHoriz, &separable_sss::inEnabled, sssVert, &separable_sss::inEnabled);
        graph.connect(materialClassify, &material_classify::outSSSTiles, sssVert, &separable_sss::inTileList);
        graph.connect(materialClassify, &material_classify::outIndirectArgs, sssVert, &separable_sss::inIndirectArgs);
        graph.connect(visibilityPass, &visibility_pass::outDepthBuffer, sssVert, &separable_sss::inDepthBuffer);
        graph.connect(sssHoriz, &separable_sss::outDiffuseSSS, sssVert, &separable_sss::inDiffuseSSS);
        graph.connect(deferredLightingLayered,
            &deferred_lighting::outShadedImage,
            sssVert,
            &separable_sss::inOutShadedImage);

        // Ray-Traced Refraction (indirect over Glass tiles, in-place)
        const auto refractNode = graph.add_node<rt_refraction>();
        connectVisibilityShadingPass(refractNode, h32<rt_refraction>{});
        graph.bind(refractNode, &rt_refraction::inEnabled, true);
        graph.bind(refractNode, &rt_refraction::inDispersion, false);
        graph.bind(refractNode, &rt_refraction::inSurfelGI, true);
        graph.make_input(refractNode, &rt_refraction::inEnabled, InRefractionEnabled);
        graph.make_input(refractNode, &rt_refraction::inDispersion, InRefractionDispersion);
        graph.make_input(refractNode, &rt_refraction::inSurfelGI, InRefractionSurfelGI);
        graph.connect(materialClassify, &material_classify::outGlassTiles, refractNode, &rt_refraction::inTileList);
        graph.connect(materialClassify,
            &material_classify::outIndirectArgs,
            refractNode,
            &rt_refraction::inIndirectArgs);
        graph.connect(visibilityPass, &visibility_pass::outDepthBuffer, refractNode, &rt_refraction::inDepthBuffer);
        graph.connect(visibilityGBuffer, &visibility_gbuffer::outGBuffer1, refractNode, &rt_refraction::inGBuffer1);
        graph.connect(sssVert, &separable_sss::outShadedImage, refractNode, &rt_refraction::inOutShadedImage);

        // Dual-lobe sharp Clearcoat Reflections (indirect over Coat tiles, in-place)
        const auto coatReflNode = graph.add_node<rt_coat_reflections>();
        connectVisibilityShadingPass(coatReflNode, h32<rt_coat_reflections>{});
        graph.connect(materialClassify,
            &material_classify::outCoatTiles,
            coatReflNode,
            &rt_coat_reflections::inTileList);
        graph.connect(materialClassify,
            &material_classify::outIndirectArgs,
            coatReflNode,
            &rt_coat_reflections::inIndirectArgs);
        graph.connect(visibilityPass,
            &visibility_pass::outDepthBuffer,
            coatReflNode,
            &rt_coat_reflections::inDepthBuffer);
        graph.connect(visibilityGBuffer,
            &visibility_gbuffer::outGBuffer1,
            coatReflNode,
            &rt_coat_reflections::inGBuffer1);
        graph.connect(refractNode,
            &rt_refraction::outShadedImage,
            coatReflNode,
            &rt_coat_reflections::inOutShadedImage);

        // Volumetric Fog (froxel inject + temporal reprojection -> integrate -> composite)
        const auto fogInject = graph.add_node<volumetric_fog_inject>();
        graph.connect(viewBuffers,
            &view_buffers_node::outCameraBuffer,
            fogInject,
            &volumetric_fog_inject::inCameraBuffer);
        graph.bind(fogInject, &volumetric_fog_inject::inSurfelGI, true);
        graph.bind(fogInject, &volumetric_fog_inject::inShadows, true);
        graph.bind(fogInject, &volumetric_fog_inject::inHistoryWeight, 0.8f);
        graph.make_input(fogInject, &volumetric_fog_inject::inSurfelGI, InFogSurfelGI);
        graph.make_input(fogInject, &volumetric_fog_inject::inShadows, InFogShadows);
        graph.make_input(fogInject, &volumetric_fog_inject::inHistoryWeight, InFogHistoryWeight);
        graph.connect(viewBuffers, &view_buffers_node::outTimeBuffer, fogInject, &volumetric_fog_inject::inTimeBuffer);
        graph.connect(viewBuffers, &view_buffers_node::inSceneTlas, fogInject, &volumetric_fog_inject::inSceneTlas);
        graph.connect(viewLightData,
            &view_light_data_provider::inFogSettings,
            fogInject,
            &volumetric_fog_inject::inFogSettings);
        graph.connect(viewLightData,
            &view_light_data_provider::inFogSettingsBuffer,
            fogInject,
            &volumetric_fog_inject::inFogSettingsBuffer);
        graph.connect(viewLightData,
            &view_light_data_provider::inFogVolumesBuffer,
            fogInject,
            &volumetric_fog_inject::inFogVolumesBuffer);
        graph.connect(viewLightData,
            &view_light_data_provider::inLightConfig,
            fogInject,
            &volumetric_fog_inject::inLightConfig);
        graph.connect(viewLightData,
            &view_light_data_provider::inLightBuffer,
            fogInject,
            &volumetric_fog_inject::inLightBuffer);
        graph.connect(viewLightData,
            &view_light_data_provider::inSkyboxSettingsBuffer,
            fogInject,
            &volumetric_fog_inject::inSkyboxSettingsBuffer);
        graph.connect(visibilityPass,
            &visibility_pass::outDepthBuffer,
            fogInject,
            &volumetric_fog_inject::inDepthBuffer);

        const auto particleSim = graph.add_node<particle_simulate>();
        graph.make_input(particleSim, &particle_simulate::inEmitters, InParticleEmitters);

        const auto particleFogInject = graph.add_node<particle_fog_inject>();
        graph.connect(viewBuffers,
            &view_buffers_node::outCameraBuffer,
            particleFogInject,
            &particle_fog_inject::inCameraBuffer);
        graph.connect(viewLightData,
            &view_light_data_provider::inFogSettings,
            particleFogInject,
            &particle_fog_inject::inFogSettings);
        graph.connect(viewLightData,
            &view_light_data_provider::inFogSettingsBuffer,
            particleFogInject,
            &particle_fog_inject::inFogSettingsBuffer);
        graph.connect(fogInject,
            &volumetric_fog_inject::outScatteringVolume,
            particleFogInject,
            &particle_fog_inject::inOutScatteringVolume);
        graph.connect(particleSim,
            &particle_simulate::outRenderItems,
            particleFogInject,
            &particle_fog_inject::inEmitters);

        const auto fogIntegrate = graph.add_node<volumetric_fog_integrate>();
        graph.connect(viewBuffers,
            &view_buffers_node::outCameraBuffer,
            fogIntegrate,
            &volumetric_fog_integrate::inCameraBuffer);
        graph.connect(viewLightData,
            &view_light_data_provider::inFogSettings,
            fogIntegrate,
            &volumetric_fog_integrate::inFogSettings);
        graph.connect(viewLightData,
            &view_light_data_provider::inFogSettingsBuffer,
            fogIntegrate,
            &volumetric_fog_integrate::inFogSettingsBuffer);
        graph.connect(particleFogInject,
            &particle_fog_inject::outScatteringVolume,
            fogIntegrate,
            &volumetric_fog_integrate::inScatteringVolume);

        const auto fogComposite = graph.add_node<volumetric_fog_composite>();
        graph.connect(viewBuffers,
            &view_buffers_node::outCameraBuffer,
            fogComposite,
            &volumetric_fog_composite::inCameraBuffer);
        graph.connect(viewLightData,
            &view_light_data_provider::inFogSettingsBuffer,
            fogComposite,
            &volumetric_fog_composite::inFogSettingsBuffer);
        graph.connect(visibilityPass,
            &visibility_pass::outDepthBuffer,
            fogComposite,
            &volumetric_fog_composite::inDepthBuffer);
        graph.connect(fogIntegrate,
            &volumetric_fog_integrate::outIntegratedVolume,
            fogComposite,
            &volumetric_fog_composite::inIntegratedVolume);
        graph.connect(coatReflNode,
            &rt_coat_reflections::outShadedImage,
            fogComposite,
            &volumetric_fog_composite::inOutShadedImage);

        // Forward transparent GPU particles (after volumetric fog composite, before tone mapping)
        const auto particleRender = graph.add_node<particle_render>();
        graph.connect(particleSim, &particle_simulate::outRenderItems, particleRender, &particle_render::inEmitters);
        graph.connect(viewBuffers,
            &view_buffers_node::outCameraBuffer,
            particleRender,
            &particle_render::inCameraBuffer);
        graph.connect(visibilityPass,
            &visibility_pass::outDepthBuffer,
            particleRender,
            &particle_render::inDepthBuffer);
        graph.connect(fogComposite,
            &volumetric_fog_composite::outShadedImage,
            particleRender,
            &particle_render::inOutShadedImage);

        // Optional post-transparent HDR hook for games
        const auto postTransparentSelect = graph.add_node<optional_texture_override>();
        graph.connect(particleRender,
            &particle_render::outShadedImage,
            postTransparentSelect,
            &optional_texture_override::inDefault);
        graph.make_output(particleRender, &particle_render::outShadedImage, OutPreToneMapHDR);
        graph.make_input(postTransparentSelect, &optional_texture_override::inOverride, InPostTransparentHDR);

        // Shared exposure input so secondary outputs (RT debug, path-tracing) don't pull in the lit pipeline.
        const auto exposureProvider = graph.add_node<exposure_provider>();
        graph.bind(exposureProvider, &exposure_provider::inExposure, 1.f);
        graph.make_input(exposureProvider, &exposure_provider::inExposure, InExposure);

        // Outputs of the main passes
        const auto toneMapping = graph.add_node<tone_mapping_node>();
        graph.connect(postTransparentSelect,
            &optional_texture_override::outTexture,
            toneMapping,
            &tone_mapping_node::inHDR);
        graph.connect(exposureProvider, &exposure_provider::inExposure, toneMapping, &tone_mapping_node::inExposure);

        // Copies to the output textures
        if (cfg.withPicking)
        {
            const auto selectionOutline = graph.add_node<selection_outline>();
            graph.connect(toneMapping, &tone_mapping_node::outLDR, selectionOutline, &selection_outline::inImage);
            graph.connect(visibilityPass,
                &visibility_pass::outVisibilityBuffer,
                selectionOutline,
                &selection_outline::inVisibilityBuffer);
            graph.connect(viewBuffers,
                &view_buffers_node::inInstanceTables,
                selectionOutline,
                &selection_outline::inInstanceTables);
            graph.connect(viewBuffers,
                &view_buffers_node::inInstanceBuffers,
                selectionOutline,
                &selection_outline::inInstanceBuffers);
            graph.make_input(selectionOutline, &selection_outline::inSelectionConfiguration, InSelectionConfiguration);
            graph.make_output(selectionOutline, &selection_outline::outImage, OutLitImage);
        }
        else
        {
            graph.make_output(toneMapping, &tone_mapping_node::outLDR, OutLitImage);
        }

        graph.make_output(visibilityDebug, &visibility_debug::outShadedImage, OutDebugImage);

        {
            // Ray-Tracing debug pass outputs HDR, and has its own tone-mapping, which leats to the RT debug output
            const auto raytracingDebug = graph.add_node<raytracing_debug>();

            connectShadingPass(raytracingDebug, h32<raytracing_debug>{});

            const auto rtToneMapping = graph.add_node<tone_mapping_node>();
            graph.connect(raytracingDebug, &raytracing_debug::outShadedImage, rtToneMapping, &tone_mapping_node::inHDR);
            graph.connect(exposureProvider,
                &exposure_provider::inExposure,
                rtToneMapping,
                &tone_mapping_node::inExposure);

            graph.make_output(rtToneMapping, &tone_mapping_node::outLDR, OutRTDebugImage);
        }

        // Path-Tracing:
        // - OutPathTracingImage: pure RT primary rays + bounces
        // - OutPathTracingIndirectImage: rasterized visibility buffer primary hit + RT bounces
        {
            const auto addPathTracingPipeline = [&](bool useVisibilityBuffer, string_view outputName)
            {
                const auto pathtracingNode = graph.add_node<pathtracing>();
                const auto ptDenoiser = graph.add_node<nrd_reblur_pathtracing>();

                if (useVisibilityBuffer)
                {
                    connectVisibilityShadingPass(pathtracingNode, h32<pathtracing>{});
                    graph.connect(visibilityPass,
                        &visibility_pass::inEntitySetBuffer,
                        pathtracingNode,
                        &pathtracing::inEntitySetBuffer);
                }
                else
                {
                    connectShadingPass(pathtracingNode, h32<pathtracing>{});
                }

                graph.bind(pathtracingNode, &pathtracing::inUseVisibilityBuffer, useVisibilityBuffer);

                graph.bind(ptDenoiser, &nrd_reblur_pathtracing::inSplitScreen, 0.f);
                graph.make_input(ptDenoiser, &nrd_reblur_pathtracing::inSplitScreen, InNrdSplitScreen);

                graph.connect(viewBuffers,
                    &view_buffers_node::inResolution,
                    ptDenoiser,
                    &nrd_reblur_pathtracing::inResolution);
                graph.connect(viewBuffers,
                    &view_buffers_node::inCameraData,
                    ptDenoiser,
                    &nrd_reblur_pathtracing::inCamera);
                graph.connect(pathtracingNode,
                    &pathtracing::outDiffRadianceHitDist,
                    ptDenoiser,
                    &nrd_reblur_pathtracing::inDiffRadianceHitDist);
                graph.connect(pathtracingNode,
                    &pathtracing::outSpecRadianceHitDist,
                    ptDenoiser,
                    &nrd_reblur_pathtracing::inSpecRadianceHitDist);
                graph.connect(pathtracingNode, &pathtracing::outAlbedo, ptDenoiser, &nrd_reblur_pathtracing::inAlbedo);
                graph.connect(pathtracingNode,
                    &pathtracing::outEmissive,
                    ptDenoiser,
                    &nrd_reblur_pathtracing::inEmissive);
                graph.connect(pathtracingNode, &pathtracing::outViewZ, ptDenoiser, &nrd_reblur_pathtracing::inViewZ);
                graph.connect(pathtracingNode,
                    &pathtracing::outNormalRoughness,
                    ptDenoiser,
                    &nrd_reblur_pathtracing::inNormalRoughness);
                graph.connect(extraBuffersNode,
                    &visibility_extra_buffers::outMotionVectors,
                    ptDenoiser,
                    &nrd_reblur_pathtracing::inMotionVectors);

                const auto ptToneMapping = graph.add_node<tone_mapping_node>();

                if (useVisibilityBuffer)
                {
                    // Composite volumetric fog + forward particles over hybrid path-tracing output using the
                    // rasterized depth buffer. Uses its own fog inject node with inSurfelGI = false so it doesn't
                    // pull the surfel GI pipeline into path-tracing frames.
                    const auto ptFogInject = graph.add_node<volumetric_fog_inject>();
                    graph.connect(viewBuffers,
                        &view_buffers_node::outCameraBuffer,
                        ptFogInject,
                        &volumetric_fog_inject::inCameraBuffer);
                    graph.bind(ptFogInject, &volumetric_fog_inject::inSurfelGI, false);
                    graph.bind(ptFogInject, &volumetric_fog_inject::inShadows, true);
                    graph.bind(ptFogInject, &volumetric_fog_inject::inHistoryWeight, 0.8f);
                    graph.connect(viewBuffers,
                        &view_buffers_node::outTimeBuffer,
                        ptFogInject,
                        &volumetric_fog_inject::inTimeBuffer);
                    graph.connect(viewBuffers,
                        &view_buffers_node::inSceneTlas,
                        ptFogInject,
                        &volumetric_fog_inject::inSceneTlas);
                    graph.connect(viewLightData,
                        &view_light_data_provider::inFogSettings,
                        ptFogInject,
                        &volumetric_fog_inject::inFogSettings);
                    graph.connect(viewLightData,
                        &view_light_data_provider::inFogSettingsBuffer,
                        ptFogInject,
                        &volumetric_fog_inject::inFogSettingsBuffer);
                    graph.connect(viewLightData,
                        &view_light_data_provider::inFogVolumesBuffer,
                        ptFogInject,
                        &volumetric_fog_inject::inFogVolumesBuffer);
                    graph.connect(viewLightData,
                        &view_light_data_provider::inLightConfig,
                        ptFogInject,
                        &volumetric_fog_inject::inLightConfig);
                    graph.connect(viewLightData,
                        &view_light_data_provider::inLightBuffer,
                        ptFogInject,
                        &volumetric_fog_inject::inLightBuffer);
                    graph.connect(viewLightData,
                        &view_light_data_provider::inSkyboxSettingsBuffer,
                        ptFogInject,
                        &volumetric_fog_inject::inSkyboxSettingsBuffer);
                    graph.connect(visibilityPass,
                        &visibility_pass::outDepthBuffer,
                        ptFogInject,
                        &volumetric_fog_inject::inDepthBuffer);

                    const auto ptParticleFogInject = graph.add_node<particle_fog_inject>();
                    graph.connect(viewBuffers,
                        &view_buffers_node::outCameraBuffer,
                        ptParticleFogInject,
                        &particle_fog_inject::inCameraBuffer);
                    graph.connect(viewLightData,
                        &view_light_data_provider::inFogSettings,
                        ptParticleFogInject,
                        &particle_fog_inject::inFogSettings);
                    graph.connect(viewLightData,
                        &view_light_data_provider::inFogSettingsBuffer,
                        ptParticleFogInject,
                        &particle_fog_inject::inFogSettingsBuffer);
                    graph.connect(ptFogInject,
                        &volumetric_fog_inject::outScatteringVolume,
                        ptParticleFogInject,
                        &particle_fog_inject::inOutScatteringVolume);
                    graph.connect(particleSim,
                        &particle_simulate::outRenderItems,
                        ptParticleFogInject,
                        &particle_fog_inject::inEmitters);

                    const auto ptFogIntegrate = graph.add_node<volumetric_fog_integrate>();
                    graph.connect(viewBuffers,
                        &view_buffers_node::outCameraBuffer,
                        ptFogIntegrate,
                        &volumetric_fog_integrate::inCameraBuffer);
                    graph.connect(viewLightData,
                        &view_light_data_provider::inFogSettings,
                        ptFogIntegrate,
                        &volumetric_fog_integrate::inFogSettings);
                    graph.connect(viewLightData,
                        &view_light_data_provider::inFogSettingsBuffer,
                        ptFogIntegrate,
                        &volumetric_fog_integrate::inFogSettingsBuffer);
                    graph.connect(ptParticleFogInject,
                        &particle_fog_inject::outScatteringVolume,
                        ptFogIntegrate,
                        &volumetric_fog_integrate::inScatteringVolume);

                    const auto ptFogComposite = graph.add_node<volumetric_fog_composite>();
                    graph.connect(viewBuffers,
                        &view_buffers_node::outCameraBuffer,
                        ptFogComposite,
                        &volumetric_fog_composite::inCameraBuffer);
                    graph.connect(viewLightData,
                        &view_light_data_provider::inFogSettingsBuffer,
                        ptFogComposite,
                        &volumetric_fog_composite::inFogSettingsBuffer);
                    graph.connect(visibilityPass,
                        &visibility_pass::outDepthBuffer,
                        ptFogComposite,
                        &volumetric_fog_composite::inDepthBuffer);
                    graph.connect(ptFogIntegrate,
                        &volumetric_fog_integrate::outIntegratedVolume,
                        ptFogComposite,
                        &volumetric_fog_composite::inIntegratedVolume);
                    graph.connect(ptDenoiser,
                        &nrd_reblur_pathtracing::outShadedImage,
                        ptFogComposite,
                        &volumetric_fog_composite::inOutShadedImage);

                    const auto ptParticleRender = graph.add_node<particle_render>();
                    graph.connect(particleSim,
                        &particle_simulate::outRenderItems,
                        ptParticleRender,
                        &particle_render::inEmitters);
                    graph.connect(viewBuffers,
                        &view_buffers_node::outCameraBuffer,
                        ptParticleRender,
                        &particle_render::inCameraBuffer);
                    graph.connect(visibilityPass,
                        &visibility_pass::outDepthBuffer,
                        ptParticleRender,
                        &particle_render::inDepthBuffer);
                    graph.connect(ptFogComposite,
                        &volumetric_fog_composite::outShadedImage,
                        ptParticleRender,
                        &particle_render::inOutShadedImage);

                    graph.connect(ptParticleRender,
                        &particle_render::outShadedImage,
                        ptToneMapping,
                        &tone_mapping_node::inHDR);
                }
                else
                {
                    graph.connect(ptDenoiser,
                        &nrd_reblur_pathtracing::outShadedImage,
                        ptToneMapping,
                        &tone_mapping_node::inHDR);
                }

                graph.connect(exposureProvider,
                    &exposure_provider::inExposure,
                    ptToneMapping,
                    &tone_mapping_node::inExposure);

                graph.make_output(ptToneMapping, &tone_mapping_node::outLDR, outputName);
            };

            addPathTracingPipeline(false, OutPathTracingImage);
            addPathTracingPipeline(true, OutPathTracingIndirectImage);
        }

        // Culling + draw call generation
        const auto frustumCulling = graph.add_node<frustum_culling>();
        const auto drawCallGenerator = graph.add_node<draw_call_generator>();

        {
            graph.connect(viewBuffers,
                &view_buffers_node::outCameraBuffer,
                frustumCulling,
                &frustum_culling::inCameraBuffer);

            graph.connect(viewBuffers,
                &view_buffers_node::inMeshDatabase,
                frustumCulling,
                &frustum_culling::inMeshDatabase);

            graph.connect(viewBuffers,
                &view_buffers_node::inInstanceTables,
                frustumCulling,
                &frustum_culling::inInstanceTables);

            graph.connect(viewBuffers,
                &view_buffers_node::inInstanceBuffers,
                frustumCulling,
                &frustum_culling::inInstanceBuffers);

            graph.connect(renderWorldData,
                &render_world_provider::inOutRenderWorld,
                frustumCulling,
                &frustum_culling::inRenderWorld);

            // We need to read mesh handles from instance data to generate draw calls

            graph.connect(viewBuffers,
                &view_buffers_node::inInstanceTables,
                drawCallGenerator,
                &draw_call_generator::inInstanceTables);

            graph.connect(viewBuffers,
                &view_buffers_node::inInstanceBuffers,
                drawCallGenerator,
                &draw_call_generator::inInstanceBuffers);

            graph.connect(renderWorldData,
                &render_world_provider::inOutRenderWorld,
                drawCallGenerator,
                &draw_call_generator::inRenderWorld);

            // Connect the draw data

            graph.connect(frustumCulling,
                &frustum_culling::outDrawBufferData,
                drawCallGenerator,
                &draw_call_generator::inDrawBufferData);

            graph.connect(frustumCulling,
                &frustum_culling::outDrawBufferData,
                visibilityPass,
                &visibility_pass::inDrawData);

            graph.connect(drawCallGenerator,
                &draw_call_generator::outDrawCallBuffer,
                visibilityPass,
                &visibility_pass::inDrawCallBuffer);

            graph.connect(viewBuffers,
                &view_buffers_node::inMeshDatabase,
                drawCallGenerator,
                &draw_call_generator::inMeshDatabase);
        }

        graph.connect(viewBuffers,
            &view_buffers_node::outCameraBuffer,
            extraBuffersNode,
            &visibility_extra_buffers::inCameraBuffer);

        graph.connect(viewBuffers,
            &view_buffers_node::inMeshDatabase,
            extraBuffersNode,
            &visibility_extra_buffers::inMeshDatabase);

        graph.connect(viewBuffers,
            &view_buffers_node::inInstanceTables,
            extraBuffersNode,
            &visibility_extra_buffers::inInstanceTables);

        graph.connect(viewBuffers,
            &view_buffers_node::inInstanceBuffers,
            extraBuffersNode,
            &visibility_extra_buffers::inInstanceBuffers);

        graph.connect(visibilityPass,
            &visibility_pass::outVisibilityBuffer,
            extraBuffersNode,
            &visibility_extra_buffers::inVisibilityBuffer);

        graph.connect(visibilityPass,
            &visibility_pass::outLastFrameDepthBuffer,
            extraBuffersNode,
            &visibility_extra_buffers::inLastFrameDepth);

        graph.connect(visibilityPass,
            &visibility_pass::outDepthBuffer,
            extraBuffersNode,
            &visibility_extra_buffers::inCurrentDepth);

        graph.make_output(extraBuffersNode, &visibility_extra_buffers::outDisocclusionMask, OutDisocclusionMask);
        graph.make_output(extraBuffersNode, &visibility_extra_buffers::outMotionVectors, OutMotionVectors);

        // Picking
        if (cfg.withPicking)
        {
            const auto pickingVisibilityPass = graph.add_node<visibility_pass>();
            const auto pickingGBuffer = graph.add_node<visibility_gbuffer>();
            const auto entityPicking = graph.add_node<entity_picking>();

            graph.bind(pickingVisibilityPass, &visibility_pass::isPickingInstance, true);

            graph.connect(renderWorldData,
                &render_world_provider::inOutRenderWorld,
                pickingVisibilityPass,
                &visibility_pass::inRenderWorld);

            graph.connect(viewBuffers,
                &view_buffers_node::inResolution,
                pickingVisibilityPass,
                &visibility_pass::inResolution);

            graph.connect(viewBuffers,
                &view_buffers_node::outCameraBuffer,
                pickingVisibilityPass,
                &visibility_pass::inCameraBuffer);

            graph.connect(viewBuffers,
                &view_buffers_node::inMeshDatabase,
                pickingVisibilityPass,
                &visibility_pass::inMeshDatabase);

            graph.connect(viewBuffers,
                &view_buffers_node::inInstanceTables,
                pickingVisibilityPass,
                &visibility_pass::inInstanceTables);

            graph.connect(viewBuffers,
                &view_buffers_node::inInstanceBuffers,
                pickingVisibilityPass,
                &visibility_pass::inInstanceBuffers);

            graph.connect(visibilityPass,
                &visibility_pass::inEntitySetBuffer,
                pickingVisibilityPass,
                &visibility_pass::inEntitySetBuffer);

            graph.connect(frustumCulling,
                &frustum_culling::outDrawBufferData,
                pickingVisibilityPass,
                &visibility_pass::inDrawData);

            graph.connect(drawCallGenerator,
                &draw_call_generator::outDrawCallBuffer,
                pickingVisibilityPass,
                &visibility_pass::inDrawCallBuffer);

            graph.make_input(pickingVisibilityPass, &visibility_pass::inPickingConfiguration, InPickingConfiguration);

            // The picking GBuffer reconstructs position and normal from the picking visibility buffer
            connectShadingPass(pickingGBuffer, h32<visibility_gbuffer>{});

            graph.connect(pickingVisibilityPass,
                &visibility_pass::outVisibilityBuffer,
                pickingGBuffer,
                &visibility_gbuffer::inVisibilityBuffer);

            graph.connect(visibilityPass,
                &visibility_pass::inEntitySetBuffer,
                pickingGBuffer,
                &visibility_gbuffer::inEntitySetBuffer);

            graph.connect(pickingVisibilityPass,
                &visibility_pass::outVisibilityBuffer,
                entityPicking,
                &entity_picking::inVisibilityBuffer);

            graph.connect(viewBuffers,
                &view_buffers_node::inInstanceTables,
                entityPicking,
                &entity_picking::inInstanceTables);

            graph.connect(viewBuffers,
                &view_buffers_node::inInstanceBuffers,
                entityPicking,
                &entity_picking::inInstanceBuffers);

            graph.connect(viewBuffers,
                &view_buffers_node::outCameraBuffer,
                entityPicking,
                &entity_picking::inCameraBuffer);

            graph.connect(pickingVisibilityPass,
                &visibility_pass::outDepthBuffer,
                entityPicking,
                &entity_picking::inDepthBuffer);

            graph.connect(pickingGBuffer, &visibility_gbuffer::outGBuffer1, entityPicking, &entity_picking::inGBuffer1);

            graph.connect(pickingVisibilityPass,
                &visibility_pass::inPickingConfiguration,
                entityPicking,
                &entity_picking::inPickingConfiguration);

            // This is quite awkward admittedly, but if no output is active the node is culled
            graph.make_output(entityPicking, &entity_picking::outPickingResult, OutPicking);
        }

        // RTAO
        {
            const auto rtaoNode = graph.add_node<rtao>();

            graph.make_input(rtaoNode, &rtao::inBias, InRTAOBias);
            graph.make_input(rtaoNode, &rtao::inMaxDistance, InRTAOMaxDistance);
            graph.make_input(rtaoNode, &rtao::inMaxHistoryWeight, InRTAOMaxHistoryWeight);
            graph.bind(rtaoNode, &rtao::inHalfRes, false);
            graph.make_input(rtaoNode, &rtao::inHalfRes, InRTAOHalfRes);
            graph.make_output(rtaoNode, &rtao::outRTAmbientOcclusion, OutRTAmbientOcclusion);

            graph.connect(viewBuffers, &view_buffers_node::outCameraBuffer, rtaoNode, &rtao::inCameraBuffer);
            graph.connect(visibilityPass, &visibility_pass::outDepthBuffer, rtaoNode, &rtao::inDepthBuffer);
            graph.connect(visibilityGBuffer, &visibility_gbuffer::outGBuffer1, rtaoNode, &rtao::inGBuffer1);

            graph.connect(extraBuffersNode,
                &visibility_extra_buffers::outDisocclusionMask,
                rtaoNode,
                &rtao::inDisocclusionMask);

            graph.connect(extraBuffersNode,
                &visibility_extra_buffers::outMotionVectors,
                rtaoNode,
                &rtao::inMotionVectors);

            graph.connect(viewBuffers, &view_buffers_node::inSceneTlas, rtaoNode, &rtao::inSceneTlas);
            graph.connect(viewBuffers, &view_buffers_node::inMeshDatabase, rtaoNode, &rtao::inMeshDatabase);
            graph.connect(viewBuffers, &view_buffers_node::inInstanceTables, rtaoNode, &rtao::inInstanceTables);
            graph.connect(viewBuffers, &view_buffers_node::inInstanceBuffers, rtaoNode, &rtao::inInstanceBuffers);

            const auto reblurAo = graph.add_node<nrd_reblur_ao>();

            graph.make_output(reblurAo, &nrd_reblur_ao::outAO, OutAmbientOcclusion);

            graph.connect(viewBuffers, &view_buffers_node::inResolution, reblurAo, &nrd_reblur_ao::inResolution);
            graph.connect(viewBuffers, &view_buffers_node::inCameraData, reblurAo, &nrd_reblur_ao::inCamera);
            graph.connect(rtaoNode, &rtao::inMaxDistance, reblurAo, &nrd_reblur_ao::inMaxDistance);
            graph.connect(rtaoNode, &rtao::inHalfRes, reblurAo, &nrd_reblur_ao::inHalfRes);
            graph.connect(rtaoNode, &rtao::outRTAmbientOcclusion, reblurAo, &nrd_reblur_ao::inHitDist);
            graph.connect(nrdGBufferPrep, &nrd_gbuffer_prep::outViewZ, reblurAo, &nrd_reblur_ao::inViewZ);
            graph.connect(nrdGBufferPrep,
                &nrd_gbuffer_prep::outNormalRoughness,
                reblurAo,
                &nrd_reblur_ao::inNormalRoughness);
            graph.connect(extraBuffersNode,
                &visibility_extra_buffers::outMotionVectors,
                reblurAo,
                &nrd_reblur_ao::inMotionVectors);
            graph.connect(nrdGBufferPrep, &nrd_gbuffer_prep::outHalfViewZ, reblurAo, &nrd_reblur_ao::inHalfViewZ);
            graph.connect(nrdGBufferPrep,
                &nrd_gbuffer_prep::outHalfNormalRoughness,
                reblurAo,
                &nrd_reblur_ao::inHalfNormalRoughness);
            graph.connect(nrdGBufferPrep,
                &nrd_gbuffer_prep::outHalfMotionVectors,
                reblurAo,
                &nrd_reblur_ao::inHalfMotionVectors);

            graph.connect(reblurAo, &nrd_reblur_ao::outAO, deferredLighting, &deferred_lighting::inAmbientOcclusion);
            graph.connect(reblurAo,
                &nrd_reblur_ao::outAO,
                deferredLightingLayered,
                &deferred_lighting::inAmbientOcclusion);
            graph.connect(reblurAo, &nrd_reblur_ao::outAO, coatReflNode, &rt_coat_reflections::inAmbientOcclusion);
        }

        // Surfels GI
        if (cfg.withSurfelsGI)
        {
            // Surfels tiling setup
            const auto surfelsTiling = graph.add_node<surfel_tiling>();

            graph.make_input(surfelsTiling, &surfel_tiling::inSurfelsGrid, InLastFrameSurfelsGrid);
            graph.make_input(surfelsTiling, &surfel_tiling::inSurfelsGridHeader, InLastFrameSurfelsGridHeader);
            graph.make_input(surfelsTiling, &surfel_tiling::inSurfelsGridHashMap, InLastFrameSurfelsGridHashMap);
            graph.make_input(surfelsTiling, &surfel_tiling::inSurfelsGridData, InLastFrameSurfelsGridData);
            graph.make_input(surfelsTiling, &surfel_tiling::inSurfelsData, InLastFrameSurfelData);
            graph.make_input(surfelsTiling, &surfel_tiling::inSurfelsSpawnData, InLastFrameSurfelSpawnData);
            graph.make_output(surfelsTiling, &surfel_tiling::outTileCoverageSink, OutSurfelsTileCoverageSink);
            graph.make_input(surfelsTiling,
                &surfel_tiling::inLastFrameSurfelsLightingData,
                InLastFrameSurfelsLightingData);

            graph.connect(viewBuffers,
                &view_buffers_node::outCameraBuffer,
                surfelsTiling,
                &surfel_tiling::inCameraBuffer);

            graph.connect(visibilityPass,
                &visibility_pass::outVisibilityBuffer,
                surfelsTiling,
                &surfel_tiling::inVisibilityBuffer);

            graph.connect(viewBuffers,
                &view_buffers_node::inInstanceTables,
                surfelsTiling,
                &surfel_tiling::inInstanceTables);

            graph.connect(viewBuffers,
                &view_buffers_node::inInstanceBuffers,
                surfelsTiling,
                &surfel_tiling::inInstanceBuffers);

            graph.connect(viewBuffers,
                &view_buffers_node::inMeshDatabase,
                surfelsTiling,
                &surfel_tiling::inMeshDatabase);

            const auto surfelsGI = graph.add_node<surfel_gi>();

            graph.connect(viewBuffers, &view_buffers_node::inResolution, surfelsGI, &surfel_gi::inResolution);
            graph.bind(surfelsGI, &surfel_gi::inHalfRes, true);
            graph.make_input(surfelsGI, &surfel_gi::inHalfRes, InGIHalfRes);
            graph.connect(viewBuffers, &view_buffers_node::outCameraBuffer, surfelsGI, &surfel_gi::inCameraBuffer);
            graph.connect(visibilityPass, &visibility_pass::outDepthBuffer, surfelsGI, &surfel_gi::inDepthBuffer);
            graph.connect(visibilityGBuffer, &visibility_gbuffer::outGBuffer1, surfelsGI, &surfel_gi::inGBuffer1);

            graph.make_input(surfelsGI, &surfel_gi::inSurfelsGrid, InUpdatedSurfelsGrid);
            graph.make_input(surfelsGI, &surfel_gi::inSurfelsGridHeader, InUpdatedSurfelsGridHeader);
            graph.make_input(surfelsGI, &surfel_gi::inSurfelsGridData, InUpdatedSurfelsGridData);
            graph.make_input(surfelsGI, &surfel_gi::inSurfelsGridHashMap, InUpdatedSurfelsGridHashMap);
            graph.make_input(surfelsGI, &surfel_gi::inSurfelsData, InUpdatedSurfelsData);
            graph.make_input(surfelsGI, &surfel_gi::inSurfelsLightingData, InUpdatedSurfelsLightingData);
            graph.make_input(surfelsGI, &surfel_gi::inSurfelsLightEstimatorData, InUpdatedSurfelsLightEstimatorData);
            graph.make_input(surfelsGI, &surfel_gi::inOutSurfelsLastUsage, InSurfelsLastUsage);

            const auto reblurSurfels = graph.add_node<nrd_reblur_surfels>();

            graph.connect(viewBuffers,
                &view_buffers_node::inResolution,
                reblurSurfels,
                &nrd_reblur_surfels::inResolution);
            graph.connect(viewBuffers, &view_buffers_node::inCameraData, reblurSurfels, &nrd_reblur_surfels::inCamera);
            graph.make_input(reblurSurfels, &nrd_reblur_surfels::inEnabled, InGIDenoise);
            graph.connect(surfelsGI, &surfel_gi::inHalfRes, reblurSurfels, &nrd_reblur_surfels::inHalfRes);
            graph.connect(surfelsGI, &surfel_gi::outSurfelGI, reblurSurfels, &nrd_reblur_surfels::inSurfelGI);
            graph.connect(nrdGBufferPrep, &nrd_gbuffer_prep::outHalfViewZ, reblurSurfels, &nrd_reblur_surfels::inViewZ);
            graph.connect(nrdGBufferPrep,
                &nrd_gbuffer_prep::outHalfNormalRoughness,
                reblurSurfels,
                &nrd_reblur_surfels::inNormalRoughness);
            graph.connect(nrdGBufferPrep,
                &nrd_gbuffer_prep::outHalfMotionVectors,
                reblurSurfels,
                &nrd_reblur_surfels::inMotionVectors);

            graph.connect(reblurSurfels,
                &nrd_reblur_surfels::outSurfelGI,
                deferredLighting,
                &deferred_lighting::inSurfelGI);
            graph.connect(reblurSurfels,
                &nrd_reblur_surfels::outSurfelGI,
                deferredLightingLayered,
                &deferred_lighting::inSurfelGI);
            graph.make_output(reblurSurfels, &nrd_reblur_surfels::outSurfelGI, OutGiSurfelsLitImage);
            graph.make_output(reblurSurfels, &nrd_reblur_surfels::outValidation, OutNrdGIValidation);

            // Real-Time Reflections (RT + NRD REBLUR Specular)
            {
                const auto reflectionsNode = graph.add_node<rt_reflections>();
                connectShadingPass(reflectionsNode, h32<rt_reflections>{});
                graph.bind(reflectionsNode, &rt_reflections::inHalfRes, true);
                graph.bind(reflectionsNode, &rt_reflections::inRoughnessThreshold, 0.55f);
                graph.bind(reflectionsNode, &rt_reflections::inMaxDistance, 40.f);
                graph.make_input(reflectionsNode, &rt_reflections::inHalfRes, InReflectionsHalfRes);
                graph.make_input(reflectionsNode,
                    &rt_reflections::inRoughnessThreshold,
                    InReflectionsRoughnessThreshold);
                graph.make_input(reflectionsNode, &rt_reflections::inMaxDistance, InReflectionsMaxDistance);

                graph.connect(visibilityPass,
                    &visibility_pass::outDepthBuffer,
                    reflectionsNode,
                    &rt_reflections::inDepthBuffer);
                graph.connect(visibilityGBuffer,
                    &visibility_gbuffer::outGBuffer1,
                    reflectionsNode,
                    &rt_reflections::inGBuffer1);
                graph.connect(visibilityPass,
                    &visibility_pass::outVisibilityBuffer,
                    reflectionsNode,
                    &rt_reflections::inVisibilityBuffer);

                graph.connect(surfelsGI, &surfel_gi::inSurfelsGrid, reflectionsNode, &rt_reflections::inSurfelsGrid);
                graph.connect(surfelsGI,
                    &surfel_gi::inSurfelsGridHeader,
                    reflectionsNode,
                    &rt_reflections::inSurfelsGridHeader);
                graph.connect(surfelsGI,
                    &surfel_gi::inSurfelsGridData,
                    reflectionsNode,
                    &rt_reflections::inSurfelsGridData);
                graph.connect(surfelsGI,
                    &surfel_gi::inSurfelsGridHashMap,
                    reflectionsNode,
                    &rt_reflections::inSurfelsGridHashMap);
                graph.connect(surfelsGI, &surfel_gi::inSurfelsData, reflectionsNode, &rt_reflections::inSurfelsData);
                graph.connect(surfelsGI,
                    &surfel_gi::inSurfelsLightingData,
                    reflectionsNode,
                    &rt_reflections::inSurfelsLightingData);
                graph.connect(surfelsGI,
                    &surfel_gi::inOutSurfelsLastUsage,
                    reflectionsNode,
                    &rt_reflections::inOutSurfelsLastUsage);

                graph.connect(surfelsGI, &surfel_gi::inSurfelsGrid, refractNode, &rt_refraction::inSurfelsGrid);
                graph.connect(surfelsGI,
                    &surfel_gi::inSurfelsGridHeader,
                    refractNode,
                    &rt_refraction::inSurfelsGridHeader);
                graph.connect(surfelsGI, &surfel_gi::inSurfelsGridData, refractNode, &rt_refraction::inSurfelsGridData);
                graph.connect(surfelsGI,
                    &surfel_gi::inSurfelsGridHashMap,
                    refractNode,
                    &rt_refraction::inSurfelsGridHashMap);
                graph.connect(surfelsGI, &surfel_gi::inSurfelsData, refractNode, &rt_refraction::inSurfelsData);
                graph.connect(surfelsGI,
                    &surfel_gi::inSurfelsLightingData,
                    refractNode,
                    &rt_refraction::inSurfelsLightingData);
                graph.connect(surfelsGI,
                    &surfel_gi::inOutSurfelsLastUsage,
                    refractNode,
                    &rt_refraction::inOutSurfelsLastUsage);

                graph.connect(surfelsGI, &surfel_gi::inSurfelsGrid, coatReflNode, &rt_coat_reflections::inSurfelsGrid);
                graph.connect(surfelsGI,
                    &surfel_gi::inSurfelsGridHeader,
                    coatReflNode,
                    &rt_coat_reflections::inSurfelsGridHeader);
                graph.connect(surfelsGI,
                    &surfel_gi::inSurfelsGridData,
                    coatReflNode,
                    &rt_coat_reflections::inSurfelsGridData);
                graph.connect(surfelsGI,
                    &surfel_gi::inSurfelsGridHashMap,
                    coatReflNode,
                    &rt_coat_reflections::inSurfelsGridHashMap);
                graph.connect(surfelsGI, &surfel_gi::inSurfelsData, coatReflNode, &rt_coat_reflections::inSurfelsData);
                graph.connect(surfelsGI,
                    &surfel_gi::inSurfelsLightingData,
                    coatReflNode,
                    &rt_coat_reflections::inSurfelsLightingData);
                graph.connect(surfelsGI,
                    &surfel_gi::inOutSurfelsLastUsage,
                    coatReflNode,
                    &rt_coat_reflections::inOutSurfelsLastUsage);

                graph.connect(surfelsGI, &surfel_gi::inSurfelsGrid, fogInject, &volumetric_fog_inject::inSurfelsGrid);
                graph.connect(surfelsGI,
                    &surfel_gi::inSurfelsGridHeader,
                    fogInject,
                    &volumetric_fog_inject::inSurfelsGridHeader);
                graph.connect(surfelsGI,
                    &surfel_gi::inSurfelsGridData,
                    fogInject,
                    &volumetric_fog_inject::inSurfelsGridData);
                graph.connect(surfelsGI,
                    &surfel_gi::inSurfelsGridHashMap,
                    fogInject,
                    &volumetric_fog_inject::inSurfelsGridHashMap);
                graph.connect(surfelsGI, &surfel_gi::inSurfelsData, fogInject, &volumetric_fog_inject::inSurfelsData);
                graph.connect(surfelsGI,
                    &surfel_gi::inSurfelsLightingData,
                    fogInject,
                    &volumetric_fog_inject::inSurfelsLightingData);
                graph.connect(surfelsGI,
                    &surfel_gi::inOutSurfelsLastUsage,
                    fogInject,
                    &volumetric_fog_inject::inOutSurfelsLastUsage);

                const auto reblurSpecular = graph.add_node<nrd_reblur_specular>();
                graph.connect(viewBuffers,
                    &view_buffers_node::inResolution,
                    reblurSpecular,
                    &nrd_reblur_specular::inResolution);
                graph.connect(viewBuffers,
                    &view_buffers_node::inCameraData,
                    reblurSpecular,
                    &nrd_reblur_specular::inCamera);
                graph.connect(reflectionsNode,
                    &rt_reflections::outReflections,
                    reblurSpecular,
                    &nrd_reblur_specular::inReflections);
                graph.connect(reflectionsNode,
                    &rt_reflections::inHalfRes,
                    reblurSpecular,
                    &nrd_reblur_specular::inHalfRes);
                graph.connect(nrdGBufferPrep,
                    &nrd_gbuffer_prep::outHalfViewZ,
                    reblurSpecular,
                    &nrd_reblur_specular::inHalfViewZ);
                graph.connect(nrdGBufferPrep,
                    &nrd_gbuffer_prep::outHalfNormalRoughness,
                    reblurSpecular,
                    &nrd_reblur_specular::inHalfNormalRoughness);
                graph.connect(nrdGBufferPrep,
                    &nrd_gbuffer_prep::outHalfMotionVectors,
                    reblurSpecular,
                    &nrd_reblur_specular::inHalfMotionVectors);
                graph.connect(nrdGBufferPrep,
                    &nrd_gbuffer_prep::outViewZ,
                    reblurSpecular,
                    &nrd_reblur_specular::inViewZ);
                graph.connect(nrdGBufferPrep,
                    &nrd_gbuffer_prep::outNormalRoughness,
                    reblurSpecular,
                    &nrd_reblur_specular::inNormalRoughness);
                graph.connect(extraBuffersNode,
                    &visibility_extra_buffers::outMotionVectors,
                    reblurSpecular,
                    &nrd_reblur_specular::inMotionVectors);

                graph.connect(reblurSpecular,
                    &nrd_reblur_specular::outReflections,
                    deferredLighting,
                    &deferred_lighting::inReflections);
                graph.connect(reblurSpecular,
                    &nrd_reblur_specular::outReflections,
                    deferredLightingLayered,
                    &deferred_lighting::inReflections);

                graph.make_output(reflectionsNode, &rt_reflections::outReflections, OutRTReflections);
                graph.make_output(reblurSpecular, &nrd_reblur_specular::outReflections, OutReflections);
            }

            {
                constexpr string_view outputs[] = {
                    OutGISurfelsImage,
                    OutGiSurfelsLightingImage,
                    OutGiSurfelsRayCount,
                    OutGiSurfelsInconsistency,
                    OutGiSurfelsLifetime,
                    OutGiSurfelsTileCoverage,
                };

                static_assert(u32(surfel_debug::mode::enum_max) == array_size(outputs));

                for (auto mode : enum_range<surfel_debug::mode>())
                {
                    const auto surfelsDebug = graph.add_node<surfel_debug>();

                    graph.bind(surfelsDebug, &surfel_debug::inMode, mode);

                    graph.connect(surfelsTiling,
                        &surfel_tiling::inSurfelsGrid,
                        surfelsDebug,
                        &surfel_debug::inSurfelsGrid);

                    graph.connect(surfelsTiling,
                        &surfel_tiling::inSurfelsGridHeader,
                        surfelsDebug,
                        &surfel_debug::inSurfelsGridHeader);

                    graph.connect(surfelsTiling,
                        &surfel_tiling::inSurfelsSpawnData,
                        surfelsDebug,
                        &surfel_debug::inSurfelsSpawnData);

                    graph.connect(surfelsTiling,
                        &surfel_tiling::inSurfelsGridData,
                        surfelsDebug,
                        &surfel_debug::inSurfelsGridData);

                    graph.connect(surfelsTiling,
                        &surfel_tiling::inSurfelsGridHashMap,
                        surfelsDebug,
                        &surfel_debug::inSurfelsGridHashMap);

                    graph.connect(surfelsTiling,
                        &surfel_tiling::inSurfelsData,
                        surfelsDebug,
                        &surfel_debug::inSurfelsData);

                    graph.connect(surfelsTiling,
                        &surfel_tiling::inMeshDatabase,
                        surfelsDebug,
                        &surfel_debug::inMeshDatabase);

                    graph.connect(surfelsTiling,
                        &surfel_tiling::inInstanceBuffers,
                        surfelsDebug,
                        &surfel_debug::inInstanceBuffers);

                    graph.connect(surfelsTiling,
                        &surfel_tiling::inInstanceTables,
                        surfelsDebug,
                        &surfel_debug::inInstanceTables);

                    graph.connect(surfelsTiling,
                        &surfel_tiling::outFullTileCoverage,
                        surfelsDebug,
                        &surfel_debug::inSurfelsTileCoverage);

                    graph.connect(viewBuffers,
                        &view_buffers_node::outCameraBuffer,
                        surfelsDebug,
                        &surfel_debug::inCameraBuffer);

                    graph.connect(visibilityPass,
                        &visibility_pass::outVisibilityBuffer,
                        surfelsDebug,
                        &surfel_debug::inVisibilityBuffer);

                    graph.connect(surfelsGI,
                        &surfel_gi::inSurfelsLightingData,
                        surfelsDebug,
                        &surfel_debug::inSurfelsLightingData);

                    graph.connect(surfelsGI,
                        &surfel_gi::inSurfelsLightEstimatorData,
                        surfelsDebug,
                        &surfel_debug::inSurfelsLightEstimatorData);

                    graph.connect(toneMapping, &tone_mapping_node::outLDR, surfelsDebug, &surfel_debug::inImage);

                    graph.make_output(surfelsDebug, &surfel_debug::outDebugImage, outputs[u32(mode)]);
                }
            }
        }

        return graph;
    }
}

namespace oblo::scene_data
{
    frame_graph_template create(const frame_graph_registry& registry)
    {
        frame_graph_template graph;

        graph.init(registry);

        const auto lightProvider = graph.add_node<light_provider>();

        graph.make_input(lightProvider, &light_provider::inOutLights, InLights);
        graph.make_output(lightProvider, &light_provider::outLightConfig, OutLightConfig);
        graph.make_output(lightProvider, &light_provider::outLightData, OutLightBuffer);
        graph.make_output(lightProvider, &light_provider::inOutLights, OutLights);

        // Render world node
        const auto renderWorldData = graph.add_node<render_world_provider>();
        graph.make_input(renderWorldData, &render_world_provider::inOutRenderWorld, InRenderWorld);
        graph.make_output(renderWorldData, &render_world_provider::inOutRenderWorld, OutRenderWorld);

        const auto instanceTableNode = graph.add_node<instance_table_node>();
        graph.make_output(instanceTableNode, &instance_table_node::outInstanceTables, OutInstanceTables);
        graph.make_output(instanceTableNode, &instance_table_node::outInstanceBuffers, OutInstanceBuffers);
        graph.make_output(instanceTableNode, &instance_table_node::outMeshDatabase, OutMeshDatabase);
        graph.connect(renderWorldData,
            &render_world_provider::inOutRenderWorld,
            instanceTableNode,
            &instance_table_node::inRenderWorld);

        const auto sceneTlasNode = graph.add_node<scene_tlas_node>();
        graph.make_output(sceneTlasNode, &scene_tlas_node::outSceneTlas, OutSceneTlas);
        graph.connect(renderWorldData,
            &render_world_provider::inOutRenderWorld,
            sceneTlasNode,
            &scene_tlas_node::inRenderWorld);

        const auto ecsEntitySetProvider = graph.add_node<ecs_entity_set_provider>();
        graph.make_output(ecsEntitySetProvider, &ecs_entity_set_provider::outEntitySet, OutEcsEntitySetBuffer);
        graph.connect(renderWorldData,
            &render_world_provider::inOutRenderWorld,
            ecsEntitySetProvider,
            &ecs_entity_set_provider::inRenderWorld);

        const auto envProvider = graph.add_node<environment_provider>();
        graph.make_input(envProvider, &environment_provider::inSkyboxResource, InSkyboxResource);
        graph.make_input(envProvider, &environment_provider::inSkyboxSettings, InSkyboxSettings);
        graph.make_input(envProvider, &environment_provider::inFogSettings, InFogSettings);
        graph.make_input(envProvider, &environment_provider::inFogVolumes, InFogVolumes);
        graph.make_output(envProvider, &environment_provider::outSkyboxSettingsBuffer, OutSkyboxSettingsBuffer);
        graph.make_output(envProvider, &environment_provider::inFogSettings, OutFogSettings);
        graph.make_output(envProvider, &environment_provider::outFogSettingsBuffer, OutFogSettingsBuffer);
        graph.make_output(envProvider, &environment_provider::outFogVolumesBuffer, OutFogVolumesBuffer);

        return graph;
    }
}

namespace oblo::raytraced_shadow_view
{
    frame_graph_template create(const frame_graph_registry& registry)
    {
        frame_graph_template graph;

        graph.init(registry);

        const auto shadows = graph.add_node<raytraced_shadows>();
        const auto sigma = graph.add_node<nrd_sigma_shadow>();
        const auto output = graph.add_node<shadow_output>();

        graph.bind(sigma, &nrd_sigma_shadow::inConfig, nrd_sigma_shadow_config{});

        graph.make_input(shadows, &raytraced_shadows::inResolution, InResolution);
        graph.make_input(shadows, &raytraced_shadows::inLightBuffer, InLightBuffer);
        graph.make_input(shadows, &raytraced_shadows::inCameraBuffer, InCameraBuffer);
        graph.make_input(shadows, &raytraced_shadows::inConfig, InConfig);
        graph.make_input(shadows, &raytraced_shadows::inDepthBuffer, InDepthBuffer);
        graph.make_input(shadows, &raytraced_shadows::inNormalRoughness, InNormalRoughness);
        graph.make_input(shadows, &raytraced_shadows::inHalfNormalRoughness, InHalfNormalRoughness);
        graph.make_input(shadows, &raytraced_shadows::inSceneTlas, InSceneTlas);
        graph.make_input(shadows, &raytraced_shadows::inMeshDatabase, InMeshDatabase);
        graph.make_input(shadows, &raytraced_shadows::inInstanceTables, InInstanceTables);
        graph.make_input(shadows, &raytraced_shadows::inInstanceBuffers, InInstanceBuffers);

        graph.connect(shadows, &raytraced_shadows::inResolution, sigma, &nrd_sigma_shadow::inResolution);
        graph.connect(shadows, &raytraced_shadows::inConfig, sigma, &nrd_sigma_shadow::inShadowConfig);
        graph.make_input(sigma, &nrd_sigma_shadow::inCamera, InCamera);
        graph.make_input(sigma, &nrd_sigma_shadow::inMotionVectors, InMotionVectors);
        graph.make_input(sigma, &nrd_sigma_shadow::inViewZ, InViewZ);
        graph.connect(shadows, &raytraced_shadows::inNormalRoughness, sigma, &nrd_sigma_shadow::inNormalRoughness);
        graph.make_input(sigma, &nrd_sigma_shadow::inHalfMotionVectors, InHalfMotionVectors);
        graph.make_input(sigma, &nrd_sigma_shadow::inHalfViewZ, InHalfViewZ);
        graph.connect(shadows,
            &raytraced_shadows::inHalfNormalRoughness,
            sigma,
            &nrd_sigma_shadow::inHalfNormalRoughness);
        graph.connect(shadows, &raytraced_shadows::outPenumbra, sigma, &nrd_sigma_shadow::inPenumbra);

        graph.connect(shadows, &raytraced_shadows::inConfig, output, &shadow_output::inConfig);
        graph.connect(sigma, &nrd_sigma_shadow::outShadow, output, &shadow_output::outShadow);

#ifdef OBLO_DEBUG // These are here just to be inspected
        graph.make_output(shadows, &raytraced_shadows::outShadow, "Raytraced");
        graph.make_output(shadows, &raytraced_shadows::outPenumbra, "Raytraced Penumbra");
        graph.make_output(sigma, &nrd_sigma_shadow::outShadow, "NRD Sigma Shadow");
#endif

        graph.make_output(output, &shadow_output::outShadow, OutShadow);
        graph.make_output(output, &shadow_output::outShadowSink, OutShadowSink);

        return graph;
    }
}

namespace oblo::swapchain_graph
{
    struct swapchain_image_acquire
    {
        pin::data<h32<gpu::image>> inSwapchainImageTexture;
        pin::texture outSwapchainImageResource;

        void build(const frame_graph_build_context& ctx)
        {
            const auto texture = ctx.access(inSwapchainImageTexture);
            ctx.register_texture(outSwapchainImageResource, texture);
        }
    };

    struct swapchain_image_present
    {
        h32<transfer_pass_instance> blitPass;
        h32<empty_pass_instance> emptyPass;

        pin::texture inRenderedImage;
        pin::texture inSwapchainImage;

        void build(const frame_graph_build_context& ctx)
        {
            if (ctx.has_source(inRenderedImage) && inRenderedImage != inSwapchainImage)
            {
                const auto pass = ctx.transfer_pass();
                blitPass = pass.get();
                pass.acquire(inRenderedImage, texture_usage::transfer_source);
                pass.acquire(inSwapchainImage, texture_usage::transfer_destination);
            }
            else
            {
                blitPass = {};
            }

            const auto pass = ctx.empty_pass();
            emptyPass = pass.get();
            pass.acquire(inSwapchainImage, texture_usage::present);
        }

        void execute(const frame_graph_execute_context& ctx)
        {
            if (blitPass && ctx.begin_pass(blitPass))
            {
                ctx.blit_color(inRenderedImage, inSwapchainImage);
                ctx.end_pass();
            }

            if (ctx.begin_pass(emptyPass))
            {
                ctx.end_pass();
            }
        }
    };

    frame_graph_template create(const frame_graph_registry& registry)
    {
        frame_graph_template graph;

        graph.init(registry);

        const auto acquire = graph.add_node<swapchain_image_acquire>();
        const auto present = graph.add_node<swapchain_image_present>();

        graph.make_input(acquire, &swapchain_image_acquire::inSwapchainImageTexture, InAcquiredImage);
        graph.make_output(acquire, &swapchain_image_acquire::outSwapchainImageResource, OutAcquiredImage);

        graph.make_input(present, &swapchain_image_present::inRenderedImage, InRenderedImage);
        graph.make_output(present, &swapchain_image_present::inSwapchainImage, OutPresentedImage);

        graph.connect(acquire,
            &swapchain_image_acquire::outSwapchainImageResource,
            present,
            &swapchain_image_present::inSwapchainImage);

        return graph;
    }
}

namespace oblo::surfels_gi
{
    frame_graph_template create(const frame_graph_registry& registry)
    {
        frame_graph_template graph;

        graph.init(registry);

        const auto initializer = graph.add_node<surfel_initializer>();
        const auto spawner = graph.add_node<surfel_spawner>();
        const auto update = graph.add_node<surfel_update>();
        const auto accumulateRays = graph.add_node<surfel_accumulate_raycount>();
        const auto rayTracing = graph.add_node<surfel_raytracing>();

        // Initializer setup
        graph.make_input(initializer, &surfel_initializer::inGridBounds, InGridBounds);
        graph.make_input(initializer, &surfel_initializer::inGridCellSize, InGridCellSize);
        graph.make_input(initializer, &surfel_initializer::inGridHashMapEntries, InGridHashMapEntries);
        graph.make_input(initializer, &surfel_initializer::inMaxSurfels, InMaxSurfels);

        graph.make_input(spawner, &surfel_spawner::inTileCoverageSink, InTileCoverageSink);

        graph.bind(initializer,
            &surfel_initializer::inGridBounds,
            aabb{
                .min = {.x = -128, .y = -32, .z = -128},
                .max = {.x = 128, .y = 32, .z = 128},
            });

        graph.bind(initializer, &surfel_initializer::inGridCellSize, .5f);
        graph.bind(initializer, &surfel_initializer::inGridHashMapEntries, 1u << 20);
        graph.bind(initializer, &surfel_initializer::inMaxSurfels, 1u << 16);

        // We output the surfels from last frame, then each view will contribute potentially spawning surfels
        graph.make_output(initializer, &surfel_initializer::outSurfelsGrid, OutLastFrameGrid);
        graph.make_output(initializer, &surfel_initializer::outSurfelsGridHeader, OutLastFrameGridHeader);
        graph.make_output(initializer, &surfel_initializer::outSurfelsGridData, OutLastFrameGridData);
        graph.make_output(initializer, &surfel_initializer::outSurfelsGridHashMap, OutLastFrameGridHashMap);
        graph.make_output(initializer, &surfel_initializer::outSurfelsData, OutLastFrameSurfelData);
        graph.make_output(initializer, &surfel_initializer::outSurfelsSpawnData, OutLastFrameSurfelSpawnData);
        graph.make_output(initializer, &surfel_initializer::outSurfelsLastUsage, OutSurfelsLastUsage);
        graph.make_output(initializer,
            &surfel_initializer::outLastFrameSurfelsLightingData,
            OutLastFrameSurfelsLightingData);

        // Spawner setup
        graph.connect(initializer,
            &surfel_initializer::outSurfelsSpawnData,
            spawner,
            &surfel_spawner::inOutSurfelsSpawnData);
        graph.connect(initializer, &surfel_initializer::outSurfelsData, spawner, &surfel_spawner::inOutSurfelsData);
        graph.connect(initializer, &surfel_initializer::outSurfelsStack, spawner, &surfel_spawner::inOutSurfelsStack);
        graph.connect(initializer,
            &surfel_initializer::outSurfelsStackCounter,
            spawner,
            &surfel_spawner::inOutSurfelsStackCounter);
        graph.connect(initializer,
            &surfel_initializer::outSurfelsLastUsage,
            spawner,
            &surfel_spawner::inOutSurfelsLastUsage);
        graph.connect(initializer,
            &surfel_initializer::outLastFrameSurfelsLightingData,
            spawner,
            &surfel_spawner::inOutLastFrameSurfelsLightingData);

        // Update setup
        graph.make_input(update, &surfel_update::inCameras, InCameraDataSink);
        graph.make_input(update, &surfel_update::inInstanceTables, InInstanceTables);
        graph.make_input(update, &surfel_update::inInstanceBuffers, InInstanceBuffers);
        graph.make_input(update, &surfel_update::inMeshDatabase, InMeshDatabase);
        graph.make_input(update, &surfel_update::inEntitySetBuffer, InEcsEntitySetBuffer);

        graph.connect(initializer, &surfel_initializer::outSurfelsMetrics, update, &surfel_update::inSurfelsMetrics);
        graph.connect(initializer, &surfel_initializer::inMaxSurfels, update, &surfel_update::inMaxSurfels);
        graph.connect(initializer, &surfel_initializer::outCellsCount, update, &surfel_update::inCellsCount);
        graph.connect(initializer, &surfel_initializer::inGridBounds, update, &surfel_update::inGridBounds);
        graph.connect(initializer, &surfel_initializer::inGridCellSize, update, &surfel_update::inGridCellSize);
        graph.connect(initializer,
            &surfel_initializer::inGridHashMapEntries,
            update,
            &surfel_update::inGridHashMapEntries);
        graph.connect(spawner, &surfel_spawner::inOutSurfelsData, update, &surfel_update::inOutSurfelsData);
        graph.connect(spawner, &surfel_spawner::inOutSurfelsStack, update, &surfel_update::inOutSurfelsStack);
        graph.connect(spawner,
            &surfel_spawner::inOutSurfelsStackCounter,
            update,
            &surfel_update::inOutSurfelsStackCounter);
        graph.connect(spawner, &surfel_spawner::inOutSurfelsSpawnData, update, &surfel_update::inOutSurfelsSpawnData);
        graph.connect(initializer, &surfel_initializer::outSurfelsGrid, update, &surfel_update::inOutSurfelsGrid);
        graph.connect(initializer,
            &surfel_initializer::outSurfelsGridHeader,
            update,
            &surfel_update::inOutSurfelsGridHeader);
        graph.connect(initializer,
            &surfel_initializer::outSurfelsGridHashMap,
            update,
            &surfel_update::inOutSurfelsGridHashMap);
        graph.connect(initializer,
            &surfel_initializer::outSurfelsGridData,
            update,
            &surfel_update::inOutSurfelsGridData);
        graph.connect(initializer,
            &surfel_initializer::outSurfelsLightEstimatorData,
            update,
            &surfel_update::inSurfelsLightEstimatorData);
        graph.connect(spawner, &surfel_spawner::inOutSurfelsLastUsage, update, &surfel_update::inOutSurfelsLastUsage);

        graph.make_output(update, &surfel_update::inOutSurfelsData, OutUpdatedSurfelData);
        graph.make_output(update, &surfel_update::inOutSurfelsGrid, OutUpdatedSurfelGrid);
        graph.make_output(update, &surfel_update::inOutSurfelsGridHeader, OutUpdatedSurfelGridHeader);
        graph.make_output(update, &surfel_update::inOutSurfelsGridData, OutUpdatedSurfelGridData);
        graph.make_output(update, &surfel_update::inOutSurfelsGridHashMap, OutUpdatedSurfelGridHashMap);

        // Accumulate ray count setup
        graph.connect(update,
            &surfel_update::inOutSurfelsData,
            accumulateRays,
            &surfel_accumulate_raycount::inSurfelsData);

        graph.connect(initializer,
            &surfel_initializer::inMaxSurfels,
            accumulateRays,
            &surfel_accumulate_raycount::inMaxSurfels);

        // Ray-Tracing setup
        graph.connect(initializer,
            &surfel_initializer::outSurfelsMetrics,
            rayTracing,
            &surfel_raytracing::inSurfelsMetrics);

        graph.make_input(rayTracing, &surfel_raytracing::inMaxRayPaths, InMaxRayPaths);
        graph.make_input(rayTracing, &surfel_raytracing::inGIMultiplier, InGIMultiplier);
        graph.make_input(rayTracing, &surfel_raytracing::inLightBuffer, InLightBuffer);
        graph.make_input(rayTracing, &surfel_raytracing::inLightConfig, InLightConfig);
        graph.make_input(rayTracing, &surfel_raytracing::inSkyboxSettingsBuffer, InSkyboxSettingsBuffer);

        graph.bind(rayTracing, &surfel_raytracing::inMaxRayPaths, 1u << 20);
        graph.bind(rayTracing, &surfel_raytracing::inGIMultiplier, 1.f);

        graph.connect(update, &surfel_update::inOutSurfelsGrid, rayTracing, &surfel_raytracing::inOutSurfelsGrid);
        graph.connect(update,
            &surfel_update::inOutSurfelsGridHeader,
            rayTracing,
            &surfel_raytracing::inOutSurfelsGridHeader);
        graph.connect(update,
            &surfel_update::inOutSurfelsGridHashMap,
            rayTracing,
            &surfel_raytracing::inOutSurfelsGridHashMap);
        graph.connect(update,
            &surfel_update::inOutSurfelsGridData,
            rayTracing,
            &surfel_raytracing::inOutSurfelsGridData);
        graph.connect(update, &surfel_update::inOutSurfelsData, rayTracing, &surfel_raytracing::inOutSurfelsData);
        graph.connect(update, &surfel_update::inMeshDatabase, rayTracing, &surfel_raytracing::inMeshDatabase);
        graph.connect(update, &surfel_update::inInstanceTables, rayTracing, &surfel_raytracing::inInstanceTables);
        graph.connect(update, &surfel_update::inInstanceBuffers, rayTracing, &surfel_raytracing::inInstanceBuffers);
        graph.make_input(rayTracing, &surfel_raytracing::inSceneTlas, InSceneTlas);
        graph.connect(initializer, &surfel_initializer::inMaxSurfels, rayTracing, &surfel_raytracing::inMaxSurfels);
        graph.connect(initializer,
            &surfel_initializer::outSurfelsLightEstimatorData,
            rayTracing,
            &surfel_raytracing::inOutSurfelsLightEstimatorData);

        graph.connect(spawner,
            &surfel_spawner::inOutLastFrameSurfelsLightingData,
            rayTracing,
            &surfel_raytracing::inLastFrameSurfelsLightingData);

        graph.connect(initializer,
            &surfel_initializer::outSurfelsLightingData,
            rayTracing,
            &surfel_raytracing::inOutSurfelsLightingData);

        graph.connect(update,
            &surfel_update::inOutSurfelsLastUsage,
            rayTracing,
            &surfel_raytracing::inOutSurfelsLastUsage);

        graph.connect(accumulateRays,
            &surfel_accumulate_raycount::outTotalRayCount,
            rayTracing,
            &surfel_raytracing::inTotalRayCount);

        graph.make_output(rayTracing, &surfel_raytracing::inOutSurfelsLightingData, OutUpdatedSurfelLightingData);
        graph.make_output(rayTracing,
            &surfel_raytracing::inOutSurfelsLightEstimatorData,
            OutUpdatedSurfelLightEstimatorData);
        graph.make_output(rayTracing, &surfel_raytracing::inOutSurfelsLastUsage, OutSurfelsLastUsage);

        return graph;
    }
}

namespace oblo::asset_preview
{
    frame_graph_template create_particle_preview(const frame_graph_registry& registry)
    {
        frame_graph_template graph;
        graph.init(registry);

        const auto setup = graph.add_node<asset_preview_setup>();
        graph.make_input(setup, &asset_preview_setup::inResolution, InResolution);
        graph.make_input(setup, &asset_preview_setup::inCameraBuffer, InCameraBuffer);

        const auto sim = graph.add_node<particle_simulate>();
        graph.make_input(sim, &particle_simulate::inEmitters, InParticleEmitters);

        const auto render = graph.add_node<particle_render>();
        graph.connect(sim, &particle_simulate::outRenderItems, render, &particle_render::inEmitters);
        graph.connect(setup, &asset_preview_setup::outCameraBuffer, render, &particle_render::inCameraBuffer);
        graph.connect(setup, &asset_preview_setup::outDepth, render, &particle_render::inDepthBuffer);
        graph.connect(setup, &asset_preview_setup::outColor, render, &particle_render::inOutShadedImage);

        graph.make_output(render, &particle_render::outShadedImage, OutColor);

        return graph;
    }

    frame_graph_template create_material_preview(const frame_graph_registry& registry)
    {
        frame_graph_template graph;
        graph.init(registry);

        const auto renderWorldData = graph.add_node<render_world_provider>();
        const auto entitySet = graph.add_node<ecs_entity_set_provider>();
        const auto instanceTables = graph.add_node<instance_table_node>();
        const auto lightData = graph.add_node<light_provider>();
        const auto envData = graph.add_node<environment_provider>();
        const auto viewBuffers = graph.add_node<view_buffers_node>();
        const auto frustumCulling = graph.add_node<frustum_culling>();
        const auto drawCallGen = graph.add_node<draw_call_generator>();
        const auto visibilityPass = graph.add_node<visibility_pass>();
        const auto visibilityGBuffer = graph.add_node<visibility_gbuffer>();
        const auto matClassify = graph.add_node<material_classify>();
        const auto deferredLighting = graph.add_node<deferred_lighting>();
        const auto deferredLightingLayered = graph.add_node<deferred_lighting>();
        const auto toneMapping = graph.add_node<tone_mapping_node>();

        // External inputs
        graph.make_input(renderWorldData, &render_world_provider::inOutRenderWorld, InRenderWorld);
        graph.make_input(lightData, &light_provider::inOutLights, InLights);
        graph.make_input(envData, &environment_provider::inSkyboxResource, InSkyboxResource);
        graph.make_input(envData, &environment_provider::inSkyboxSettings, InSkyboxSettings);
        graph.make_input(viewBuffers, &view_buffers_node::inResolution, InResolution);
        graph.make_input(viewBuffers, &view_buffers_node::inCameraData, InCameraBuffer);
        graph.bind(toneMapping, &tone_mapping_node::inExposure, 1.f);
        graph.make_input(toneMapping, &tone_mapping_node::inExposure, InExposure);

        // Scene data providers
        graph.connect(renderWorldData,
            &render_world_provider::inOutRenderWorld,
            entitySet,
            &ecs_entity_set_provider::inRenderWorld);
        graph.connect(renderWorldData,
            &render_world_provider::inOutRenderWorld,
            instanceTables,
            &instance_table_node::inRenderWorld);

        // View buffers
        graph.connect(instanceTables,
            &instance_table_node::outMeshDatabase,
            viewBuffers,
            &view_buffers_node::inMeshDatabase);
        graph.connect(instanceTables,
            &instance_table_node::outInstanceTables,
            viewBuffers,
            &view_buffers_node::inInstanceTables);
        graph.connect(instanceTables,
            &instance_table_node::outInstanceBuffers,
            viewBuffers,
            &view_buffers_node::inInstanceBuffers);

        // Frustum culling & draw call generation
        graph.connect(viewBuffers,
            &view_buffers_node::outCameraBuffer,
            frustumCulling,
            &frustum_culling::inCameraBuffer);
        graph.connect(instanceTables,
            &instance_table_node::outMeshDatabase,
            frustumCulling,
            &frustum_culling::inMeshDatabase);
        graph.connect(instanceTables,
            &instance_table_node::outInstanceTables,
            frustumCulling,
            &frustum_culling::inInstanceTables);
        graph.connect(instanceTables,
            &instance_table_node::outInstanceBuffers,
            frustumCulling,
            &frustum_culling::inInstanceBuffers);
        graph.connect(renderWorldData,
            &render_world_provider::inOutRenderWorld,
            frustumCulling,
            &frustum_culling::inRenderWorld);

        graph.connect(instanceTables,
            &instance_table_node::outInstanceTables,
            drawCallGen,
            &draw_call_generator::inInstanceTables);
        graph.connect(instanceTables,
            &instance_table_node::outInstanceBuffers,
            drawCallGen,
            &draw_call_generator::inInstanceBuffers);
        graph.connect(renderWorldData,
            &render_world_provider::inOutRenderWorld,
            drawCallGen,
            &draw_call_generator::inRenderWorld);
        graph.connect(frustumCulling,
            &frustum_culling::outDrawBufferData,
            drawCallGen,
            &draw_call_generator::inDrawBufferData);
        graph.connect(instanceTables,
            &instance_table_node::outMeshDatabase,
            drawCallGen,
            &draw_call_generator::inMeshDatabase);

        // Visibility pass
        graph.connect(renderWorldData,
            &render_world_provider::inOutRenderWorld,
            visibilityPass,
            &visibility_pass::inRenderWorld);
        graph.connect(entitySet,
            &ecs_entity_set_provider::outEntitySet,
            visibilityPass,
            &visibility_pass::inEntitySetBuffer);
        graph.connect(viewBuffers, &view_buffers_node::inResolution, visibilityPass, &visibility_pass::inResolution);
        graph.connect(viewBuffers,
            &view_buffers_node::outCameraBuffer,
            visibilityPass,
            &visibility_pass::inCameraBuffer);
        graph.connect(instanceTables,
            &instance_table_node::outInstanceTables,
            visibilityPass,
            &visibility_pass::inInstanceTables);
        graph.connect(instanceTables,
            &instance_table_node::outInstanceBuffers,
            visibilityPass,
            &visibility_pass::inInstanceBuffers);
        graph.connect(instanceTables,
            &instance_table_node::outMeshDatabase,
            visibilityPass,
            &visibility_pass::inMeshDatabase);
        graph.connect(frustumCulling,
            &frustum_culling::outDrawBufferData,
            visibilityPass,
            &visibility_pass::inDrawData);
        graph.connect(drawCallGen,
            &draw_call_generator::outDrawCallBuffer,
            visibilityPass,
            &visibility_pass::inDrawCallBuffer);

        // GBuffer pass
        graph.connect(viewBuffers,
            &view_buffers_node::inResolution,
            visibilityGBuffer,
            &visibility_gbuffer::inResolution);
        graph.connect(viewBuffers,
            &view_buffers_node::outCameraBuffer,
            visibilityGBuffer,
            &visibility_gbuffer::inCameraBuffer);
        graph.connect(instanceTables,
            &instance_table_node::outMeshDatabase,
            visibilityGBuffer,
            &visibility_gbuffer::inMeshDatabase);
        graph.connect(entitySet,
            &ecs_entity_set_provider::outEntitySet,
            visibilityGBuffer,
            &visibility_gbuffer::inEntitySetBuffer);
        graph.connect(visibilityPass,
            &visibility_pass::outVisibilityBuffer,
            visibilityGBuffer,
            &visibility_gbuffer::inVisibilityBuffer);
        graph.connect(instanceTables,
            &instance_table_node::outInstanceTables,
            visibilityGBuffer,
            &visibility_gbuffer::inInstanceTables);
        graph.connect(instanceTables,
            &instance_table_node::outInstanceBuffers,
            visibilityGBuffer,
            &visibility_gbuffer::inInstanceBuffers);

        // Material classify
        graph.connect(viewBuffers, &view_buffers_node::inResolution, matClassify, &material_classify::inResolution);
        graph.connect(instanceTables,
            &instance_table_node::outInstanceTables,
            matClassify,
            &material_classify::inInstanceTables);
        graph.connect(instanceTables,
            &instance_table_node::outInstanceBuffers,
            matClassify,
            &material_classify::inInstanceBuffers);
        graph.connect(visibilityPass,
            &visibility_pass::outVisibilityBuffer,
            matClassify,
            &material_classify::inVisibilityBuffer);

        // Deferred lighting (direct + skybox IBL, Standard + Layered)
        const auto connectLighting = [&](frame_graph_template_vertex_handle pass)
        {
            graph.connect(viewBuffers, &view_buffers_node::inResolution, pass, &deferred_lighting::inResolution);
            graph.connect(viewBuffers, &view_buffers_node::outCameraBuffer, pass, &deferred_lighting::inCameraBuffer);
            graph.connect(lightData, &light_provider::inOutLights, pass, &deferred_lighting::inLights);
            graph.connect(lightData, &light_provider::outLightConfig, pass, &deferred_lighting::inLightConfig);
            graph.connect(lightData, &light_provider::outLightData, pass, &deferred_lighting::inLightBuffer);
            graph.connect(envData,
                &environment_provider::outSkyboxSettingsBuffer,
                pass,
                &deferred_lighting::inSkyboxSettingsBuffer);
            graph.connect(instanceTables,
                &instance_table_node::outInstanceTables,
                pass,
                &deferred_lighting::inInstanceTables);
            graph.connect(instanceTables,
                &instance_table_node::outInstanceBuffers,
                pass,
                &deferred_lighting::inInstanceBuffers);
            graph.connect(visibilityPass,
                &visibility_pass::outVisibilityBuffer,
                pass,
                &deferred_lighting::inVisibilityBuffer);
            graph.connect(visibilityPass, &visibility_pass::outDepthBuffer, pass, &deferred_lighting::inDepthBuffer);
            graph.connect(visibilityGBuffer, &visibility_gbuffer::outGBuffer0, pass, &deferred_lighting::inGBuffer0);
            graph.connect(visibilityGBuffer, &visibility_gbuffer::outGBuffer1, pass, &deferred_lighting::inGBuffer1);
            graph.connect(visibilityGBuffer, &visibility_gbuffer::outGBuffer2, pass, &deferred_lighting::inGBuffer2);
            graph.bind(pass, &deferred_lighting::inSkyboxIBL, true);
        };

        connectLighting(deferredLighting);
        graph.bind(deferredLighting, &deferred_lighting::inLayered, false);
        graph.connect(matClassify,
            &material_classify::outStandardTiles,
            deferredLighting,
            &deferred_lighting::inTileList);
        graph.connect(matClassify,
            &material_classify::outIndirectArgs,
            deferredLighting,
            &deferred_lighting::inIndirectArgs);

        connectLighting(deferredLightingLayered);
        graph.bind(deferredLightingLayered, &deferred_lighting::inLayered, true);
        graph.connect(matClassify,
            &material_classify::outLayeredTiles,
            deferredLightingLayered,
            &deferred_lighting::inTileList);
        graph.connect(matClassify,
            &material_classify::outIndirectArgs,
            deferredLightingLayered,
            &deferred_lighting::inIndirectArgs);
        graph.connect(deferredLighting,
            &deferred_lighting::outShadedImage,
            deferredLightingLayered,
            &deferred_lighting::inShadedImage);
        graph.connect(deferredLighting,
            &deferred_lighting::outDiffuseSSS,
            deferredLightingLayered,
            &deferred_lighting::inDiffuseSSS);

        // Separable Subsurface Scattering (Horizontal + Vertical)
        const auto sssHoriz = graph.add_node<separable_sss>();
        const auto sssVert = graph.add_node<separable_sss>();
        const auto sceneTlas = graph.add_node<scene_tlas_node>();
        const auto refractNode = graph.add_node<rt_refraction>();

        graph.connect(renderWorldData,
            &render_world_provider::inOutRenderWorld,
            sceneTlas,
            &scene_tlas_node::inRenderWorld);

        const auto connectSSS = [&](frame_graph_template_vertex_handle pass)
        {
            graph.connect(viewBuffers, &view_buffers_node::inResolution, pass, &separable_sss::inResolution);
            graph.connect(viewBuffers, &view_buffers_node::outCameraBuffer, pass, &separable_sss::inCameraBuffer);
            graph.connect(instanceTables,
                &instance_table_node::outInstanceTables,
                pass,
                &separable_sss::inInstanceTables);
            graph.connect(instanceTables,
                &instance_table_node::outInstanceBuffers,
                pass,
                &separable_sss::inInstanceBuffers);
            graph.connect(visibilityPass,
                &visibility_pass::outVisibilityBuffer,
                pass,
                &separable_sss::inVisibilityBuffer);
            graph.connect(visibilityPass, &visibility_pass::outDepthBuffer, pass, &separable_sss::inDepthBuffer);
            graph.connect(matClassify, &material_classify::outSSSTiles, pass, &separable_sss::inTileList);
            graph.connect(matClassify, &material_classify::outIndirectArgs, pass, &separable_sss::inIndirectArgs);
        };

        connectSSS(sssHoriz);
        graph.bind(sssHoriz, &separable_sss::inHorizontal, true);
        graph.bind(sssHoriz, &separable_sss::inEnabled, true);
        graph.connect(deferredLightingLayered,
            &deferred_lighting::outDiffuseSSS,
            sssHoriz,
            &separable_sss::inDiffuseSSS);

        connectSSS(sssVert);
        graph.bind(sssVert, &separable_sss::inHorizontal, false);
        graph.bind(sssVert, &separable_sss::inEnabled, true);
        graph.connect(sssHoriz, &separable_sss::outDiffuseSSS, sssVert, &separable_sss::inDiffuseSSS);
        graph.connect(deferredLightingLayered,
            &deferred_lighting::outShadedImage,
            sssVert,
            &separable_sss::inOutShadedImage);

        // Ray-Traced Refraction (no Surfels GI in preview)
        graph.bind(refractNode, &rt_refraction::inEnabled, true);
        graph.bind(refractNode, &rt_refraction::inDispersion, false);
        graph.bind(refractNode, &rt_refraction::inSurfelGI, false);
        graph.connect(viewBuffers, &view_buffers_node::inResolution, refractNode, &rt_refraction::inResolution);
        graph.connect(viewBuffers, &view_buffers_node::outCameraBuffer, refractNode, &rt_refraction::inCameraBuffer);
        graph.connect(lightData, &light_provider::outLightConfig, refractNode, &rt_refraction::inLightConfig);
        graph.connect(lightData, &light_provider::outLightData, refractNode, &rt_refraction::inLightBuffer);
        graph.connect(envData,
            &environment_provider::outSkyboxSettingsBuffer,
            refractNode,
            &rt_refraction::inSkyboxSettingsBuffer);
        graph.connect(instanceTables,
            &instance_table_node::outMeshDatabase,
            refractNode,
            &rt_refraction::inMeshDatabase);
        graph.connect(instanceTables,
            &instance_table_node::outInstanceTables,
            refractNode,
            &rt_refraction::inInstanceTables);
        graph.connect(instanceTables,
            &instance_table_node::outInstanceBuffers,
            refractNode,
            &rt_refraction::inInstanceBuffers);
        graph.connect(sceneTlas, &scene_tlas_node::outSceneTlas, refractNode, &rt_refraction::inSceneTlas);
        graph.connect(matClassify, &material_classify::outGlassTiles, refractNode, &rt_refraction::inTileList);
        graph.connect(matClassify, &material_classify::outIndirectArgs, refractNode, &rt_refraction::inIndirectArgs);
        graph.connect(visibilityPass,
            &visibility_pass::outVisibilityBuffer,
            refractNode,
            &rt_refraction::inVisibilityBuffer);
        graph.connect(visibilityPass, &visibility_pass::outDepthBuffer, refractNode, &rt_refraction::inDepthBuffer);
        graph.connect(visibilityGBuffer, &visibility_gbuffer::outGBuffer1, refractNode, &rt_refraction::inGBuffer1);
        graph.connect(sssVert, &separable_sss::outShadedImage, refractNode, &rt_refraction::inOutShadedImage);

        // Tone mapping
        graph.connect(refractNode, &rt_refraction::outShadedImage, toneMapping, &tone_mapping_node::inHDR);
        graph.make_output(toneMapping, &tone_mapping_node::outLDR, OutColor);

        return graph;
    }
}
namespace oblo
{
    frame_graph_registry create_frame_graph_registry()
    {
        frame_graph_registry registry;

        // Main view
        registry.register_node<view_buffers_node>();
        registry.register_node<view_light_data_provider>();
        registry.register_node<render_world_provider>();
        registry.register_node<frustum_culling>();
        registry.register_node<visibility_pass>();
        registry.register_node<visibility_debug>();
        registry.register_node<visibility_gbuffer>();
        registry.register_node<material_classify>();
        registry.register_node<deferred_lighting>();
        registry.register_node<draw_call_generator>();
        registry.register_node<entity_picking>();
        registry.register_node<nrd_reblur_pathtracing>();
        registry.register_node<pathtracing>();
        registry.register_node<raytracing_debug>();
        registry.register_node<selection_outline>();
        registry.register_node<tone_mapping_node>();
        registry.register_node<visibility_extra_buffers>();
        registry.register_node<nrd_reblur_ao>();
        registry.register_node<rtao>();
        registry.register_node<rt_reflections>();
        registry.register_node<rt_coat_reflections>();
        registry.register_node<rt_refraction>();
        registry.register_node<nrd_reblur_specular>();
        registry.register_node<separable_sss>();
        registry.register_node<volumetric_fog_inject>();
        registry.register_node<volumetric_fog_integrate>();
        registry.register_node<volumetric_fog_composite>();
        registry.register_node<asset_preview_setup>();
        registry.register_node<particle_fog_inject>();
        registry.register_node<particle_simulate>();
        registry.register_node<particle_render>();
        registry.register_node<optional_texture_override>();
        registry.register_node<exposure_provider>();

        // Scene data
        registry.register_node<ecs_entity_set_provider>();
        registry.register_node<light_provider>();
        registry.register_node<instance_table_node>();
        registry.register_node<scene_tlas_node>();
        registry.register_node<environment_provider>();

        // Ray-traced shadows
        registry.register_node<nrd_gbuffer_prep>();
        registry.register_node<nrd_sigma_shadow>();
        registry.register_node<raytraced_shadows>();
        registry.register_node<shadow_output>();

        // Blurs
        registry.register_node<gaussian_blur>();
        registry.register_node<box_blur>();

        // Surfels GI
        registry.register_node<surfel_initializer>();
        registry.register_node<surfel_gi>();
        registry.register_node<nrd_reblur_surfels>();
        registry.register_node<surfel_tiling>();
        registry.register_node<surfel_spawner>();
        registry.register_node<surfel_update>();
        registry.register_node<surfel_accumulate_raycount>();
        registry.register_node<surfel_raytracing>();
        registry.register_node<surfel_debug>();

        // Swapchain
        registry.register_node<swapchain_graph::swapchain_image_acquire>();
        registry.register_node<swapchain_graph::swapchain_image_present>();

        return registry;
    }
}
