#include <oblo/renderer/nodes/surfels/surfel_gi.hpp>

#include <oblo/core/utility.hpp>
#include <oblo/renderer/draw/binding_table.hpp>
#include <oblo/renderer/draw/compute_pass_initializer.hpp>
#include <oblo/renderer/graph/node_common.hpp>

namespace oblo
{
    void surfel_gi::init(const frame_graph_init_context& ctx)
    {
        giPass = ctx.register_compute_pass({
            .name = "Surfels GI Evaluate",
            .shaderSourcePath = "./vulkan/shaders/surfels/surfel_gi.slang",
        });
    }

    void surfel_gi::build(const frame_graph_build_context& ctx)
    {
        giPassInstance = ctx.compute_pass(giPass, {});

        const auto resolution = ctx.access(inResolution);
        const vec2u halfRes{round_up_div(resolution.x, 2u), round_up_div(resolution.y, 2u)};

        ctx.acquire(inCameraBuffer, buffer_usage::uniform);
        ctx.acquire(inDepthBuffer, texture_usage::shader_read);
        ctx.acquire(inGBuffer1, texture_usage::storage_read);

        ctx.acquire(inSurfelsGrid, buffer_usage::storage_read);
        ctx.acquire(inSurfelsGridHeader, buffer_usage::storage_read);
        ctx.acquire(inSurfelsGridData, buffer_usage::storage_read);
        ctx.acquire(inSurfelsGridHashMap, buffer_usage::storage_read);
        ctx.acquire(inSurfelsData, buffer_usage::storage_read);
        ctx.acquire(inSurfelsLightingData, buffer_usage::storage_read);
        ctx.acquire(inOutSurfelsLastUsage, buffer_usage::storage_write);

        ctx.create(outSurfelGI,
            {
                .width = halfRes.x,
                .height = halfRes.y,
                .format = gpu::image_format::r16g16b16a16_sfloat,
                .debugLabel = "Surfels GI",
            },
            texture_usage::storage_write);
    }

    void surfel_gi::execute(const frame_graph_execute_context& ctx)
    {
        binding_table bindingTable;

        bindingTable.bind_buffers({
            {"b_CameraBuffer"_hsv, inCameraBuffer},
            {"b_SurfelsGrid"_hsv, inSurfelsGrid},
            {"b_SurfelsGridHeader"_hsv, inSurfelsGridHeader},
            {"b_SurfelsGridData"_hsv, inSurfelsGridData},
            {"b_SurfelsGridHashMap"_hsv, inSurfelsGridHashMap},
            {"b_SurfelsData"_hsv, inSurfelsData},
            {"b_InSurfelsLighting"_hsv, inSurfelsLightingData},
            {"b_SurfelsLastUsage"_hsv, inOutSurfelsLastUsage},
        });

        bindingTable.bind_textures({
            {"t_InDepthBuffer"_hsv, inDepthBuffer},
            {"t_InGBuffer1"_hsv, inGBuffer1},
            {"t_OutSurfelGI"_hsv, outSurfelGI},
        });

        if (const auto pass = ctx.begin_pass(giPassInstance))
        {
            const auto resolution = ctx.access(inResolution);
            const vec2u halfRes{round_up_div(resolution.x, 2u), round_up_div(resolution.y, 2u)};

            ctx.bind_descriptor_sets(bindingTable);

            ctx.dispatch_compute(round_up_div(halfRes.x, 8u), round_up_div(halfRes.y, 8u), 1);

            ctx.end_pass();
        }
    }
}
