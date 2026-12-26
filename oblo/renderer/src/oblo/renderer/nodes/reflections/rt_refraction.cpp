#include <oblo/renderer/nodes/reflections/rt_refraction.hpp>

#include <oblo/core/utility.hpp>
#include <oblo/renderer/draw/binding_table.hpp>
#include <oblo/renderer/draw/compute_pass_initializer.hpp>
#include <oblo/renderer/graph/node_common.hpp>
#include <oblo/renderer/nodes/visibility/material_classify.hpp>

namespace oblo
{
    void rt_refraction::init(const frame_graph_init_context& ctx)
    {
        refractPass = ctx.register_compute_pass({
            .name = "Ray-Traced Refraction",
            .shaderSourcePath = "./vulkan/shaders/reflections/rt_refraction.slang",
        });
    }

    void rt_refraction::build(const frame_graph_build_context& ctx)
    {
        if (!ctx.access(inEnabled))
        {
            passInstance = {};
            ctx.reroute(inOutShadedImage, outShadedImage);
            return;
        }

        const bool useDispersion = ctx.access(inDispersion);
        const bool useSurfelGI = ctx.access(inSurfelGI);

        const hashed_string_view defines[] = {
            useDispersion ? "USE_DISPERSION 1"_hsv : "USE_DISPERSION 0"_hsv,
            useSurfelGI ? "USE_SURFEL_GI 1"_hsv : "USE_SURFEL_GI 0"_hsv,
        };

        const auto pass = ctx.compute_pass(refractPass, {.defines = defines});
        passInstance = pass.get();

        pass.acquire(inCameraBuffer, buffer_usage::uniform);
        pass.acquire(inLightConfig, buffer_usage::uniform);
        pass.acquire(inLightBuffer, buffer_usage::storage_read);
        pass.acquire(inSkyboxSettingsBuffer, buffer_usage::uniform);
        pass.acquire(inMeshDatabase, buffer_usage::storage_read);
        acquire_instance_tables(ctx, pass, inInstanceTables, inInstanceBuffers, buffer_usage::storage_read);
        pass.acquire(inTileList, buffer_usage::storage_read);
        pass.acquire(inIndirectArgs, buffer_usage::indirect);

        if (useSurfelGI)
        {
            pass.acquire(inSurfelsGrid, buffer_usage::storage_read);
            pass.acquire(inSurfelsGridHeader, buffer_usage::storage_read);
            pass.acquire(inSurfelsGridData, buffer_usage::storage_read);
            pass.acquire(inSurfelsGridHashMap, buffer_usage::storage_read);
            pass.acquire(inSurfelsData, buffer_usage::storage_read);
            pass.acquire(inSurfelsLightingData, buffer_usage::storage_read);
            pass.acquire(inOutSurfelsLastUsage, buffer_usage::storage_write);
        }

        pass.acquire(inDepthBuffer, texture_usage::shader_read);
        pass.acquire(inGBuffer1, texture_usage::storage_read);
        pass.acquire(inVisibilityBuffer, texture_usage::storage_read);
        pass.acquire(inOutShadedImage, texture_usage::storage_write);
        ctx.reroute(inOutShadedImage, outShadedImage);
    }

    void rt_refraction::execute(const frame_graph_execute_context& ctx)
    {
        if (!passInstance)
        {
            return;
        }

        binding_table bindingTable;

        bindingTable.bind_buffers({
            {"b_CameraBuffer"_hsv, inCameraBuffer},
            {"b_LightConfig"_hsv, inLightConfig},
            {"b_LightData"_hsv, inLightBuffer},
            {"b_SkyboxSettings"_hsv, inSkyboxSettingsBuffer},
            {"b_MeshTables"_hsv, inMeshDatabase},
            {"b_InstanceTables"_hsv, inInstanceTables},
            {"b_GlassTiles"_hsv, inTileList},
        });

        if (ctx.access(inSurfelGI))
        {
            bindingTable.bind_buffers({
                {"b_SurfelsGrid"_hsv, inSurfelsGrid},
                {"b_SurfelsGridHeader"_hsv, inSurfelsGridHeader},
                {"b_SurfelsGridData"_hsv, inSurfelsGridData},
                {"b_SurfelsGridHashMap"_hsv, inSurfelsGridHashMap},
                {"b_SurfelsData"_hsv, inSurfelsData},
                {"b_InSurfelsLighting"_hsv, inSurfelsLightingData},
                {"b_SurfelsLastUsage"_hsv, inOutSurfelsLastUsage},
            });
        }

        bindingTable.bind_textures({
            {"t_InDepthBuffer"_hsv, inDepthBuffer},
            {"t_InGBuffer1"_hsv, inGBuffer1},
            {"t_InVisibilityBuffer"_hsv, inVisibilityBuffer},
            {"t_InOutShadedImage"_hsv, inOutShadedImage},
        });

        bindingTable.bind("u_SceneTLAS"_hsv, inSceneTlas);

        if (const auto pass = ctx.begin_pass(passInstance))
        {
            ctx.bind_descriptor_sets(bindingTable);
            ctx.dispatch_compute_indirect(inIndirectArgs, material_classify::kOffsetGlass);
            ctx.end_pass();
        }
    }
}
