#pragma once

#include <oblo/core/string/string_view.hpp>
#include <oblo/renderer/graph/frame_graph_template.hpp>

namespace oblo::main_view
{
    constexpr string_view InPickingConfiguration{"Picking Configuration"};
    constexpr string_view InSelectionConfiguration{"Selection Configuration"};
    constexpr string_view InResolution{"Resolution"};
    constexpr string_view InCamera{"Camera"};
    constexpr string_view InTime{"Time"};
    constexpr string_view InMeshDatabase{"MeshDatabase"};
    constexpr string_view InInstanceTables{"InstanceTables"};
    constexpr string_view InInstanceBuffers{"InstanceBuffers"};
    constexpr string_view InSceneTlas{"SceneTlas"};
    constexpr string_view InEcsEntitySetBuffer{"EcsEntitySetBuffer"};

    constexpr string_view InRenderWorld{"RenderWorld"};
    constexpr string_view InLights{"LightData"};
    constexpr string_view InLightBuffer{"LightDataBuffer"};
    constexpr string_view InLightConfig{"LightConfig"};
    constexpr string_view InLastFrameSurfelsGrid{"LastFrameSurfelsGrid"};
    constexpr string_view InLastFrameSurfelsGridHeader{"LastFrameSurfelsGridHeader"};
    constexpr string_view InLastFrameSurfelsGridHashMap{"LastFrameSurfelsGridHashMap"};
    constexpr string_view InLastFrameSurfelsGridData{"LastFrameSurfelsGridData"};
    constexpr string_view InLastFrameSurfelData{"LastFrameSurfelData"};
    constexpr string_view InLastFrameSurfelSpawnData{"LastFrameSurfelSpawnData"};
    constexpr string_view InLastFrameSurfelsLightingData{"LastFrameSurfelsLightingData"};
    constexpr string_view InUpdatedSurfelsGrid{"UpdatedSurfelsGrid"};
    constexpr string_view InUpdatedSurfelsGridHeader{"UpdatedSurfelsGridHeader"};
    constexpr string_view InUpdatedSurfelsGridData{"UpdatedSurfelsGridData"};
    constexpr string_view InUpdatedSurfelsGridHashMap{"UpdatedSurfelsGridHashMap"};
    constexpr string_view InUpdatedSurfelsData{"UpdatedSurfelsData"};
    constexpr string_view InUpdatedSurfelsLightingData{"UpdatedSurfelsLightingData"};
    constexpr string_view InUpdatedSurfelsLightEstimatorData{"UpdatedSurfelsLightEstimatorData"};
    constexpr string_view InSurfelsLastUsage{"SurfelsLastUsage"};
    constexpr string_view InShadowSink{"ShadowSink"};
    constexpr string_view InSkyboxSettingsBuffer{"SkyboxSettingsBuffer"};
    constexpr string_view InFogSettings{"FogSettings"};
    constexpr string_view InFogSettingsBuffer{"FogSettingsBuffer"};
    constexpr string_view InFogVolumesBuffer{"FogVolumesBuffer"};

    constexpr string_view InRTAOBias{"RTAOBias"};
    constexpr string_view InRTAOMaxDistance{"RTAOMaxDistance"};
    constexpr string_view InRTAOMaxHistoryWeight{"RTAOMaxHistoryWeight"};
    constexpr string_view InRTAOHalfRes{"RTAOHalfRes"};
    constexpr string_view InGIDenoise{"GIDenoise"};
    constexpr string_view InGIHalfRes{"GIHalfRes"};
    constexpr string_view InNrdHalfRes{"NRDHalfRes"};
    constexpr string_view InNrdSplitScreen{"NRDSplitScreen"};
    constexpr string_view InNrdEnableAntiFirefly{"NRDEnableAntiFirefly"};
    constexpr string_view InNrdDiffusePrepassBlurRadius{"NRDDiffusePrepassBlurRadius"};
    constexpr string_view InNrdSpecularPrepassBlurRadius{"NRDSpecularPrepassBlurRadius"};
    constexpr string_view InExposure{"Exposure"};
    constexpr string_view InReflectionsHalfRes{"ReflectionsHalfRes"};
    constexpr string_view InReflectionsRoughnessThreshold{"ReflectionsRoughnessThreshold"};
    constexpr string_view InReflectionsMaxDistance{"ReflectionsMaxDistance"};
    constexpr string_view InRefractionEnabled{"RefractionEnabled"};
    constexpr string_view InRefractionDispersion{"RefractionDispersion"};
    constexpr string_view InRefractionSurfelGI{"RefractionSurfelGI"};
    constexpr string_view InFogSurfelGI{"FogSurfelGI"};
    constexpr string_view InFogShadows{"FogShadows"};
    constexpr string_view InFogHistoryWeight{"FogHistoryWeight"};
    constexpr string_view InSSSEnabled{"SSSEnabled"};
    constexpr string_view InParticleEmitters{"ParticleEmitters"};
    constexpr string_view InPostTransparentHDR{"PostTransparentHDR"};

    constexpr string_view InDebugMode{"Debug Mode"};

    constexpr string_view OutResolution{"Resolution"};
    constexpr string_view OutCamera{"Camera"};
    constexpr string_view OutCameraDataSink{"CameraDataSink"};
    constexpr string_view OutCameraBuffer{"CameraBuffer"};
    constexpr string_view OutDepthBuffer{"DepthBuffer"};
    constexpr string_view OutLastFrameDepthBuffer{"LastFrameDepthBuffer"};
    constexpr string_view OutVisibilityBuffer{"VisibilityBuffer"};
    constexpr string_view OutPreToneMapHDR{"PreToneMapHDR"};
    constexpr string_view OutLitImage{"LitOutput"};
    constexpr string_view OutDebugImage{"DebugOutput"};
    constexpr string_view OutGISurfelsImage{"DebugGISurfelsOutput"};
    constexpr string_view OutGiSurfelsLightingImage{"DebugGILightingOutput"};
    constexpr string_view OutGiSurfelsLitImage{"DebugGILitOutput"};
    constexpr string_view OutGiSurfelsRayCount{"DebugtGiSurfelsRayCount"};
    constexpr string_view OutGiSurfelsInconsistency{"DebugtGiSurfelsInconsistency"};
    constexpr string_view OutGiSurfelsLifetime{"DebugtGiSurfelsLifetime"};
    constexpr string_view OutGiSurfelsTileCoverage{"DebugtGiSurfelsTileCoverage"};
    constexpr string_view OutRTDebugImage{"DebugRTOutput"};
    constexpr string_view OutSurfelsTileCoverageSink{"SurfelsGITileOutput"};
    constexpr string_view OutDisocclusionMask{"DisocclusionMask"};
    constexpr string_view OutMotionVectors{"MotionVectors"};
    constexpr string_view OutNrdViewZ{"NRDViewZ"};
    constexpr string_view OutNrdNormalRoughness{"NRDNormalRoughness"};
    constexpr string_view OutNrdHalfViewZ{"NRDHalfViewZ"};
    constexpr string_view OutNrdHalfNormalRoughness{"NRDHalfNormalRoughness"};
    constexpr string_view OutNrdHalfMotionVectors{"NRDHalfMotionVectors"};
    constexpr string_view OutNrdGIValidation{"NRDGIValidation"};
    constexpr string_view OutRTAmbientOcclusion{"RT AmbientOcclusion"};
    constexpr string_view OutAmbientOcclusion{"AmbientOcclusion"};
    constexpr string_view OutRTReflections{"RT Reflections"};
    constexpr string_view OutReflections{"Reflections"};
    constexpr string_view OutPathTracingImage{"Path-Tracing Output"};
    constexpr string_view OutPathTracingIndirectImage{"Path-Tracing Indirect Output"};

    constexpr string_view OutPicking{"OutPicking"};

    struct config
    {
        bool withPicking{false};
        bool withSurfelsGI{true};
    };

    frame_graph_template create(const frame_graph_registry& registry, const config& cfg = {});
}

namespace oblo::raytraced_ambient_occlusion
{
    constexpr string_view InCameraBuffer{"CameraBuffer"};
    constexpr string_view InLightBuffer{"LightBuffer"};
    constexpr string_view InVisibilityBuffer{"VisibilityBuffer"};
    constexpr string_view InMeshDatabase{"MeshDatabase"};
    constexpr string_view InInstanceTables{"InstanceTables"};
    constexpr string_view InInstanceBuffers{"InstanceBuffers"};
    constexpr string_view InSceneTlas{"SceneTlas"};
    constexpr string_view InDisocclusionMask{"DisocclusionMask"};
    constexpr string_view InMotionVectors{"MotionVectors"};

    constexpr string_view OutAmbientOcclusion{"AmbientOcclusion"};

    frame_graph_template create(const frame_graph_registry& registry);
}

namespace oblo::scene_data
{
    constexpr string_view InRenderWorld{"RenderWorld"};
    constexpr string_view InLights{"LightData"};
    constexpr string_view InSkyboxResource{"InSkyboxResource"};
    constexpr string_view InSkyboxSettings{"SkyboxSettings"};
    constexpr string_view InFogSettings{"FogSettings"};

    constexpr string_view OutRenderWorld{"RenderWorld"};
    constexpr string_view OutLights{"LightData"};
    constexpr string_view OutLightBuffer{"LightDataBuffer"};
    constexpr string_view OutLightConfig{"LightConfig"};
    constexpr string_view OutMeshDatabase{"MeshDatabase"};
    constexpr string_view OutInstanceTables{"InstanceTables"};
    constexpr string_view OutInstanceBuffers{"InstanceBuffers"};
    constexpr string_view OutSceneTlas{"SceneTlas"};
    constexpr string_view OutEcsEntitySetBuffer{"EcsEntitySetBuffer"};
    constexpr string_view OutSkyboxSettingsBuffer{"OutSkyboxSettingsBuffer"};
    constexpr string_view OutFogSettings{"FogSettings"};
    constexpr string_view OutFogSettingsBuffer{"OutFogSettingsBuffer"};
    constexpr string_view OutFogVolumesBuffer{"OutFogVolumesBuffer"};
    constexpr string_view InFogVolumes{"FogVolumes"};

    frame_graph_template create(const frame_graph_registry& registry);
}

namespace oblo::raytraced_shadow_view
{
    constexpr string_view InCamera{"Camera"};
    constexpr string_view InCameraBuffer{"CameraBuffer"};
    constexpr string_view InLightBuffer{"LightBuffer"};
    constexpr string_view InResolution{"Resolution"};
    constexpr string_view InConfig{"Config"};
    constexpr string_view InDepthBuffer{"DepthBuffer"};
    constexpr string_view InSceneTlas{"SceneTlas"};
    constexpr string_view InMotionVectors{"MotionVectors"};
    constexpr string_view InViewZ{"ViewZ"};
    constexpr string_view InNormalRoughness{"NormalRoughness"};
    constexpr string_view InHalfMotionVectors{"HalfMotionVectors"};
    constexpr string_view InHalfViewZ{"HalfViewZ"};
    constexpr string_view InHalfNormalRoughness{"HalfNormalRoughness"};
    constexpr string_view InMeshDatabase{"MeshDatabase"};
    constexpr string_view InInstanceTables{"InstanceTables"};
    constexpr string_view InInstanceBuffers{"InstanceBuffers"};

    constexpr string_view OutShadow{"Shadow"};
    constexpr string_view OutShadowSink{"ShadowSink"};

    frame_graph_template create(const frame_graph_registry& registry);
}

namespace oblo::surfels_gi
{
    constexpr string_view InCameraDataSink{"CameraDataSink"};
    constexpr string_view InGridBounds{"GridBounds"};
    constexpr string_view InGridCellSize{"GridCellSize"};
    constexpr string_view InGridHashMapEntries{"GridHashMapEntries"};
    constexpr string_view InMaxSurfels{"MaxSurfels"};
    constexpr string_view InMaxRayPaths{"MaxRayPaths"};
    constexpr string_view InGIMultiplier{"GIMultiplier"};
    constexpr string_view InTileCoverageSink{"TileCoverageSink"};
    constexpr string_view InEcsEntitySetBuffer{"EcsEntitySetBuffer"};
    constexpr string_view InMeshDatabase{"MeshDatabase"};
    constexpr string_view InInstanceTables{"InstanceTables"};
    constexpr string_view InInstanceBuffers{"InstanceBuffers"};
    constexpr string_view InSceneTlas{"SceneTlas"};
    constexpr string_view InLightBuffer{"LightDataBuffer"};
    constexpr string_view InLightConfig{"LightConfig"};
    constexpr string_view InSkyboxSettingsBuffer{"SkyboxSettingsBuffer"};

    constexpr string_view OutLastFrameGrid{"LastGrid"};
    constexpr string_view OutLastFrameGridHeader{"LastGridHeader"};
    constexpr string_view OutLastFrameGridData{"LastGridData"};
    constexpr string_view OutLastFrameGridHashMap{"LastGridHashMap"};
    constexpr string_view OutLastFrameSurfelData{"LastSurfelData"};
    constexpr string_view OutLastFrameSurfelSpawnData{"LastSurfelSpawnData"};
    constexpr string_view OutLastFrameSurfelsLightingData{"LastFrameSurfelsLightingData"};
    constexpr string_view OutUpdatedSurfelGrid{"UpdatedSurfelGrid"};
    constexpr string_view OutUpdatedSurfelGridHeader{"UpdatedSurfelGridHeader"};
    constexpr string_view OutUpdatedSurfelGridHashMap{"UpdatedSurfelGridHashMap"};
    constexpr string_view OutUpdatedSurfelGridData{"UpdatedSurfelGridData"};
    constexpr string_view OutUpdatedSurfelData{"UpdatedSurfelData"};
    constexpr string_view OutUpdatedSurfelLightingData{"UpdatedSurfelLightingData"};
    constexpr string_view OutUpdatedSurfelLightEstimatorData{"UpdatedSurfelLightEstimatorData"};
    constexpr string_view OutSurfelsLastUsage{"SurfelsLastUsage"};

    frame_graph_template create(const frame_graph_registry& registry);
}

namespace oblo::swapchain_graph
{
    constexpr string_view InAcquiredImage{"AcquiredImage"};
    constexpr string_view OutAcquiredImage{"AcquiredImage"};
    constexpr string_view InRenderedImage{"ImageToPresent"};
    constexpr string_view OutPresentedImage{"PresentedImage"};

    frame_graph_template create(const frame_graph_registry& registry);
}

namespace oblo::asset_preview
{
    constexpr string_view InResolution{"Resolution"};
    constexpr string_view InCameraBuffer{"CameraBuffer"};
    constexpr string_view InParticleEmitters{"ParticleEmitters"};
    constexpr string_view InRenderWorld{"RenderWorld"};
    constexpr string_view InLights{"LightData"};
    constexpr string_view InSkyboxResource{"InSkyboxResource"};
    constexpr string_view InSkyboxSettings{"SkyboxSettings"};
    constexpr string_view InExposure{"Exposure"};
    constexpr string_view OutColor{"Color"};

    frame_graph_template create_particle_preview(const frame_graph_registry& registry);
    frame_graph_template create_material_preview(const frame_graph_registry& registry);
}

namespace oblo
{
    frame_graph_registry create_frame_graph_registry();
}