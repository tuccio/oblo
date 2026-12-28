#include <oblo/renderer/nodes/fog/volumetric_fog.hpp>

#include <oblo/math/vec2u.hpp>
#include <oblo/renderer/draw/binding_table.hpp>
#include <oblo/renderer/draw/compute_pass_initializer.hpp>
#include <oblo/renderer/graph/node_common.hpp>

#include <algorithm>

namespace oblo
{
    namespace
    {
        struct fog_grid_size
        {
            u32 width;
            u32 height;
            u32 depth;
        };

        struct fog_inject_params
        {
            u32 historyValid;
            f32 historyWeight;
            u32 _padding[2];
        };

        fog_grid_size get_clamped_grid_size(const fog_settings& settings)
        {
            return {
                .width = std::clamp(settings.gridWidth ? settings.gridWidth : 160u, 16u, 512u),
                .height = std::clamp(settings.gridHeight ? settings.gridHeight : 90u, 16u, 512u),
                .depth = std::clamp(settings.gridDepth ? settings.gridDepth : 128u, 16u, 256u),
            };
        }
    }

    void volumetric_fog_inject::init(const frame_graph_init_context& ctx)
    {
        injectPass = ctx.register_compute_pass({
            .name = "Volumetric Fog Inject",
            .shaderSourcePath = "./vulkan/shaders/fog/fog_inject.slang",
        });
    }

    void volumetric_fog_inject::build(const frame_graph_build_context& ctx)
    {
        const bool useSurfelGI = ctx.has_source(inSurfelsGrid) && ctx.access(inSurfelGI);
        const bool useShadows = ctx.access(inShadows);

        const hashed_string_view defines[] = {
            useSurfelGI ? "USE_SURFEL_GI 1"_hsv : "USE_SURFEL_GI 0"_hsv,
            useShadows ? "USE_SHADOWS 1"_hsv : "USE_SHADOWS 0"_hsv,
        };

        const auto pass = ctx.compute_pass(injectPass, {.defines = defines});
        passInstance = pass.get();

        pass.acquire(inCameraBuffer, buffer_usage::uniform);
        pass.acquire(inTimeBuffer, buffer_usage::uniform);
        pass.acquire(inFogSettingsBuffer, buffer_usage::uniform);
        pass.acquire(inFogVolumesBuffer, buffer_usage::storage_read);
        pass.acquire(inLightConfig, buffer_usage::uniform);
        pass.acquire(inLightBuffer, buffer_usage::storage_read);
        pass.acquire(inSkyboxSettingsBuffer, buffer_usage::uniform);
        pass.acquire(inDepthBuffer, texture_usage::shader_read);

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

        const fog_grid_size grid = get_clamped_grid_size(ctx.access(inFogSettings));

        const bool gridChanged = historyGridWidth != grid.width || historyGridHeight != grid.height ||
            historyGridDepth != grid.depth;

        if (gridChanged)
        {
            historyGridWidth = grid.width;
            historyGridHeight = grid.height;
            historyGridDepth = grid.depth;
            historyValid = false;
        }

        const fog_inject_params params{
            .historyValid = historyValid ? 1u : 0u,
            .historyWeight = std::clamp(ctx.access(inHistoryWeight), 0.f, 0.98f),
            ._padding = {},
        };

        historyParamsBuffer = pass.create_dynamic_buffer(
            buffer_resource_initializer{
                .size = sizeof(fog_inject_params),
                .data = as_bytes(span{&params, 1}),
            },
            buffer_usage::uniform);

        const u8 writeIdx = outputIndex;
        const u8 readIdx = 1u - outputIndex;

        const pin::texture historyVolumes[] = {
            historyVolume0,
            historyVolume1,
        };

        currHistoryPin = historyVolumes[writeIdx];
        prevHistoryPin = historyVolumes[readIdx];

        const texture_resource_initializer volumeInit{
            .width = grid.width,
            .height = grid.height,
            .format = gpu::image_format::r16g16b16a16_sfloat,
            .stableId = stable_id_gen{}.make_texture(0),
            .debugLabel = "Volumetric Fog Scattering",
            .depth = grid.depth,
            .extraUsages = gpu::image_usage::storage,
        };

        pass.create(currHistoryPin, volumeInit, texture_usage::storage_write);
        pass.create(prevHistoryPin, volumeInit, texture_usage::shader_read);
        ctx.reroute(currHistoryPin, outScatteringVolume);

        outputIndex = readIdx;
        historyValid = true;
    }

    void volumetric_fog_inject::execute(const frame_graph_execute_context& ctx)
    {
        const fog_grid_size grid = get_clamped_grid_size(ctx.access(inFogSettings));

        binding_table bindingTable;

        bindingTable.bind_buffers({
            {"b_CameraBuffer"_hsv, inCameraBuffer},
            {"b_TimeBuffer"_hsv, inTimeBuffer},
            {"b_FogSettings"_hsv, inFogSettingsBuffer},
            {"b_FogVolumes"_hsv, inFogVolumesBuffer},
            {"b_LightConfig"_hsv, inLightConfig},
            {"b_LightData"_hsv, inLightBuffer},
            {"b_SkyboxSettings"_hsv, inSkyboxSettingsBuffer},
            {"b_FogInjectParams"_hsv, historyParamsBuffer},
        });

        if (ctx.has_source(inSurfelsGrid) && ctx.access(inSurfelGI))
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
            {"t_InHistoryScatteringVolume"_hsv, prevHistoryPin},
            {"t_OutScatteringVolume"_hsv, currHistoryPin},
        });

        bindingTable.bind("u_SceneTLAS"_hsv, inSceneTlas);

        if (const auto pass = ctx.begin_pass(passInstance))
        {
            ctx.bind_descriptor_sets(bindingTable);
            ctx.dispatch_compute(round_up_div(grid.width, 4u),
                round_up_div(grid.height, 4u),
                round_up_div(grid.depth, 4u));
            ctx.end_pass();
        }
    }

    void volumetric_fog_integrate::init(const frame_graph_init_context& ctx)
    {
        integratePass = ctx.register_compute_pass({
            .name = "Volumetric Fog Integrate",
            .shaderSourcePath = "./vulkan/shaders/fog/fog_integrate.slang",
        });
    }

    void volumetric_fog_integrate::build(const frame_graph_build_context& ctx)
    {
        const auto pass = ctx.compute_pass(integratePass, {});
        passInstance = pass.get();

        pass.acquire(inCameraBuffer, buffer_usage::uniform);
        pass.acquire(inFogSettingsBuffer, buffer_usage::uniform);
        pass.acquire(inScatteringVolume, texture_usage::shader_read);

        const fog_grid_size grid = get_clamped_grid_size(ctx.access(inFogSettings));

        pass.create(outIntegratedVolume,
            {
                .width = grid.width,
                .height = grid.height,
                .format = gpu::image_format::r16g16b16a16_sfloat,
                .debugLabel = "Volumetric Fog Integrated",
                .depth = grid.depth,
            },
            texture_usage::storage_write);
    }

    void volumetric_fog_integrate::execute(const frame_graph_execute_context& ctx)
    {
        const fog_grid_size grid = get_clamped_grid_size(ctx.access(inFogSettings));

        binding_table bindingTable;

        bindingTable.bind_buffers({
            {"b_CameraBuffer"_hsv, inCameraBuffer},
            {"b_FogSettings"_hsv, inFogSettingsBuffer},
        });

        bindingTable.bind_textures({
            {"t_InScatteringVolume"_hsv, inScatteringVolume},
            {"t_OutIntegratedVolume"_hsv, outIntegratedVolume},
        });

        if (const auto pass = ctx.begin_pass(passInstance))
        {
            ctx.bind_descriptor_sets(bindingTable);
            ctx.dispatch_compute(round_up_div(grid.width, 8u), round_up_div(grid.height, 8u), 1u);
            ctx.end_pass();
        }
    }

    void volumetric_fog_composite::init(const frame_graph_init_context& ctx)
    {
        compositePass = ctx.register_compute_pass({
            .name = "Volumetric Fog Composite",
            .shaderSourcePath = "./vulkan/shaders/fog/fog_composite.slang",
        });
    }

    void volumetric_fog_composite::build(const frame_graph_build_context& ctx)
    {
        const auto pass = ctx.compute_pass(compositePass, {});
        passInstance = pass.get();

        pass.acquire(inCameraBuffer, buffer_usage::uniform);
        pass.acquire(inFogSettingsBuffer, buffer_usage::uniform);
        pass.acquire(inDepthBuffer, texture_usage::shader_read);
        pass.acquire(inIntegratedVolume, texture_usage::shader_read);
        pass.acquire(inOutShadedImage, texture_usage::storage_write);
        ctx.reroute(inOutShadedImage, outShadedImage);
    }

    void volumetric_fog_composite::execute(const frame_graph_execute_context& ctx)
    {
        binding_table bindingTable;

        bindingTable.bind_buffers({
            {"b_CameraBuffer"_hsv, inCameraBuffer},
            {"b_FogSettings"_hsv, inFogSettingsBuffer},
        });

        bindingTable.bind_textures({
            {"t_InDepthBuffer"_hsv, inDepthBuffer},
            {"t_InIntegratedVolume"_hsv, inIntegratedVolume},
            {"t_InOutShadedImage"_hsv, inOutShadedImage},
        });

        if (const auto pass = ctx.begin_pass(passInstance))
        {
            const vec2u resolution = ctx.get_resolution(inOutShadedImage);
            ctx.bind_descriptor_sets(bindingTable);
            ctx.dispatch_compute(round_up_div(resolution.x, 8u), round_up_div(resolution.y, 8u), 1u);
            ctx.end_pass();
        }
    }
}
