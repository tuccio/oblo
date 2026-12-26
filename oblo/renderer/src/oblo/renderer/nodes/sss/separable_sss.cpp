#include <oblo/renderer/nodes/sss/separable_sss.hpp>

#include <oblo/core/utility.hpp>
#include <oblo/renderer/draw/binding_table.hpp>
#include <oblo/renderer/draw/compute_pass_initializer.hpp>
#include <oblo/renderer/graph/node_common.hpp>
#include <oblo/renderer/nodes/visibility/material_classify.hpp>

namespace oblo
{
    void separable_sss::init(const frame_graph_init_context& ctx)
    {
        sssPass = ctx.register_compute_pass({
            .name = "Separable SSS",
            .shaderSourcePath = "./vulkan/shaders/sss/separable_sss.slang",
        });
    }

    void separable_sss::build(const frame_graph_build_context& ctx)
    {
        isHorizontal = ctx.access(inHorizontal);

        if (!ctx.access(inEnabled))
        {
            passInstance = {};
            if (isHorizontal)
            {
                ctx.reroute(inDiffuseSSS, outDiffuseSSS);
            }
            else
            {
                ctx.reroute(inOutShadedImage, outShadedImage);
            }
            return;
        }

        const hashed_string_view defines[] = {
            isHorizontal ? "HORIZONTAL 1"_hsv : "HORIZONTAL 0"_hsv,
        };

        const auto pass = ctx.compute_pass(sssPass, {.defines = defines});
        passInstance = pass.get();

        const auto resolution = ctx.access(inResolution);

        pass.acquire(inCameraBuffer, buffer_usage::uniform);
        acquire_instance_tables(ctx, pass, inInstanceTables, inInstanceBuffers, buffer_usage::storage_read);
        pass.acquire(inTileList, buffer_usage::storage_read);
        pass.acquire(inIndirectArgs, buffer_usage::indirect);

        pass.acquire(inDepthBuffer, texture_usage::shader_read);
        pass.acquire(inVisibilityBuffer, texture_usage::storage_read);
        pass.acquire(inDiffuseSSS, texture_usage::storage_read);

        if (isHorizontal)
        {
            pass.create(outDiffuseSSS,
                {
                    .width = resolution.x,
                    .height = resolution.y,
                    .format = gpu::image_format::r16g16b16a16_sfloat,
                    .debugLabel = "SSS Diffuse H",
                },
                texture_usage::storage_write);
        }
        else
        {
            pass.acquire(inOutShadedImage, texture_usage::storage_write);
            ctx.reroute(inOutShadedImage, outShadedImage);
        }
    }

    void separable_sss::execute(const frame_graph_execute_context& ctx)
    {
        if (!passInstance)
        {
            return;
        }

        binding_table bindingTable;

        bindingTable.bind_buffers({
            {"b_CameraBuffer"_hsv, inCameraBuffer},
            {"b_InstanceTables"_hsv, inInstanceTables},
            {"b_SSSTiles"_hsv, inTileList},
        });

        bindingTable.bind_textures({
            {"t_InDepthBuffer"_hsv, inDepthBuffer},
            {"t_InDiffuseSSS"_hsv, inDiffuseSSS},
            {"t_InVisibilityBuffer"_hsv, inVisibilityBuffer},
        });

        if (isHorizontal)
        {
            bindingTable.bind_textures({
                {"t_OutDiffuseSSS"_hsv, outDiffuseSSS},
            });
        }
        else
        {
            bindingTable.bind_textures({
                {"t_InOutShadedImage"_hsv, inOutShadedImage},
            });
        }

        if (const auto pass = ctx.begin_pass(passInstance))
        {
            ctx.bind_descriptor_sets(bindingTable);
            ctx.dispatch_compute_indirect(inIndirectArgs, material_classify::kOffsetSSS);
            ctx.end_pass();
        }
    }
}
