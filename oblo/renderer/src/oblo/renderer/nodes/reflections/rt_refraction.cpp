#include <oblo/renderer/nodes/reflections/rt_refraction.hpp>

#include <oblo/core/utility.hpp>
#include <oblo/renderer/draw/binding_table.hpp>
#include <oblo/renderer/draw/compute_pass_initializer.hpp>
#include <oblo/renderer/graph/node_common.hpp>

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
            ctx.reroute(inShadedImage, outShadedImage);
            return;
        }

        const bool useDispersion = ctx.access(inDispersion);
        const bool useSurfelGI = ctx.access(inSurfelGI);

        const hashed_string_view defines[] = {
            useDispersion ? "USE_DISPERSION 1"_hsv : "USE_DISPERSION 0"_hsv,
            useSurfelGI ? "USE_SURFEL_GI 1"_hsv : "USE_SURFEL_GI 0"_hsv,
        };

        passInstance = ctx.compute_pass(refractPass, {.defines = defines});

        const auto resolution = ctx.access(inResolution);

        ctx.acquire(inCameraBuffer, buffer_usage::uniform);
        ctx.acquire(inLightConfig, buffer_usage::uniform);
        ctx.acquire(inLightBuffer, buffer_usage::storage_read);
        ctx.acquire(inSkyboxSettingsBuffer, buffer_usage::uniform);
        ctx.acquire(inMeshDatabase, buffer_usage::storage_read);
        acquire_instance_tables(ctx, inInstanceTables, inInstanceBuffers, buffer_usage::storage_read);

        if (useSurfelGI)
        {
            ctx.acquire(inSurfelsGrid, buffer_usage::storage_read);
            ctx.acquire(inSurfelsGridHeader, buffer_usage::storage_read);
            ctx.acquire(inSurfelsGridData, buffer_usage::storage_read);
            ctx.acquire(inSurfelsGridHashMap, buffer_usage::storage_read);
            ctx.acquire(inSurfelsData, buffer_usage::storage_read);
            ctx.acquire(inSurfelsLightingData, buffer_usage::storage_read);
            ctx.acquire(inOutSurfelsLastUsage, buffer_usage::storage_write);
        }

        ctx.acquire(inDepthBuffer, texture_usage::shader_read);
        ctx.acquire(inGBuffer1, texture_usage::storage_read);
        ctx.acquire(inVisibilityBuffer, texture_usage::storage_read);
        ctx.acquire(inShadedImage, texture_usage::storage_read);

        ctx.create(outShadedImage,
            {
                .width = resolution.x,
                .height = resolution.y,
                .format = gpu::image_format::r16g16b16a16_sfloat,
                .debugLabel = "Shaded Image (Refraction)",
            },
            texture_usage::storage_write);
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
            {"t_InShadedImage"_hsv, inShadedImage},
            {"t_OutShadedImage"_hsv, outShadedImage},
        });

        bindingTable.bind("u_SceneTLAS"_hsv, inSceneTlas);

        if (const auto pass = ctx.begin_pass(passInstance))
        {
            const auto resolution = ctx.access(inResolution);
            ctx.bind_descriptor_sets(bindingTable);
            ctx.dispatch_compute(round_up_div(resolution.x, 8u), round_up_div(resolution.y, 8u), 1);
            ctx.end_pass();
        }
    }
}
