#include <oblo/renderer/nodes/reflections/rt_coat_reflections.hpp>

#include <oblo/core/utility.hpp>
#include <oblo/renderer/draw/binding_table.hpp>
#include <oblo/renderer/draw/compute_pass_initializer.hpp>
#include <oblo/renderer/graph/node_common.hpp>
#include <oblo/renderer/nodes/visibility/material_classify.hpp>

namespace oblo
{
    void rt_coat_reflections::init(const frame_graph_init_context& ctx)
    {
        coatPass = ctx.register_compute_pass({
            .name = "Ray-Traced Coat Reflections",
            .shaderSourcePath = "./vulkan/shaders/reflections/rt_coat_reflections.slang",
        });
    }

    void rt_coat_reflections::build(const frame_graph_build_context& ctx)
    {
        const auto pass = ctx.compute_pass(coatPass, {});
        passInstance = pass.get();

        pass.acquire(inCameraBuffer, buffer_usage::uniform);
        pass.acquire(inLightConfig, buffer_usage::uniform);
        pass.acquire(inLightBuffer, buffer_usage::storage_read);
        pass.acquire(inSkyboxSettingsBuffer, buffer_usage::uniform);
        pass.acquire(inMeshDatabase, buffer_usage::storage_read);
        acquire_instance_tables(ctx, pass, inInstanceTables, inInstanceBuffers, buffer_usage::storage_read);
        pass.acquire(inTileList, buffer_usage::storage_read);
        pass.acquire(inIndirectArgs, buffer_usage::indirect);

        pass.acquire(inSurfelsGrid, buffer_usage::storage_read);
        pass.acquire(inSurfelsGridHeader, buffer_usage::storage_read);
        pass.acquire(inSurfelsGridData, buffer_usage::storage_read);
        pass.acquire(inSurfelsGridHashMap, buffer_usage::storage_read);
        pass.acquire(inSurfelsData, buffer_usage::storage_read);
        pass.acquire(inSurfelsLightingData, buffer_usage::storage_read);
        pass.acquire(inOutSurfelsLastUsage, buffer_usage::storage_write);

        pass.acquire(inAmbientOcclusion, texture_usage::shader_read);
        pass.acquire(inDepthBuffer, texture_usage::shader_read);
        pass.acquire(inGBuffer1, texture_usage::storage_read);
        pass.acquire(inVisibilityBuffer, texture_usage::storage_read);
        pass.acquire(inOutShadedImage, texture_usage::storage_write);
        ctx.reroute(inOutShadedImage, outShadedImage);
    }

    void rt_coat_reflections::execute(const frame_graph_execute_context& ctx)
    {
        binding_table bindingTable;

        bindingTable.bind_buffers({
            {"b_CameraBuffer"_hsv, inCameraBuffer},
            {"b_LightConfig"_hsv, inLightConfig},
            {"b_LightData"_hsv, inLightBuffer},
            {"b_SkyboxSettings"_hsv, inSkyboxSettingsBuffer},
            {"b_MeshTables"_hsv, inMeshDatabase},
            {"b_InstanceTables"_hsv, inInstanceTables},
            {"b_CoatTiles"_hsv, inTileList},
            {"b_SurfelsGrid"_hsv, inSurfelsGrid},
            {"b_SurfelsGridHeader"_hsv, inSurfelsGridHeader},
            {"b_SurfelsGridData"_hsv, inSurfelsGridData},
            {"b_SurfelsGridHashMap"_hsv, inSurfelsGridHashMap},
            {"b_SurfelsData"_hsv, inSurfelsData},
            {"b_InSurfelsLighting"_hsv, inSurfelsLightingData},
            {"b_SurfelsLastUsage"_hsv, inOutSurfelsLastUsage},
        });

        bindingTable.bind_textures({
            {"t_InAmbientOcclusion"_hsv, inAmbientOcclusion},
            {"t_InDepthBuffer"_hsv, inDepthBuffer},
            {"t_InGBuffer1"_hsv, inGBuffer1},
            {"t_InVisibilityBuffer"_hsv, inVisibilityBuffer},
            {"t_InOutShadedImage"_hsv, inOutShadedImage},
        });

        bindingTable.bind("u_SceneTLAS"_hsv, inSceneTlas);

        if (const auto pass = ctx.begin_pass(passInstance))
        {
            ctx.bind_descriptor_sets(bindingTable);
            ctx.dispatch_compute_indirect(inIndirectArgs, material_classify::kOffsetCoat);
            ctx.end_pass();
        }
    }
}
