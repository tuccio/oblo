#include <oblo/renderer/nodes/sss/separable_sss.hpp>

#include <oblo/core/utility.hpp>
#include <oblo/renderer/draw/binding_table.hpp>
#include <oblo/renderer/draw/compute_pass_initializer.hpp>
#include <oblo/renderer/graph/node_common.hpp>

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
                ctx.reroute(inShadedImage, outShadedImage);
            }
            return;
        }

        const hashed_string_view defines[] = {
            isHorizontal ? "HORIZONTAL 1"_hsv : "HORIZONTAL 0"_hsv,
        };

        passInstance = ctx.compute_pass(sssPass, {.defines = defines});

        const auto resolution = ctx.access(inResolution);

        ctx.acquire(inCameraBuffer, buffer_usage::uniform);
        acquire_instance_tables(ctx, inInstanceTables, inInstanceBuffers, buffer_usage::storage_read);

        ctx.acquire(inDepthBuffer, texture_usage::shader_read);
        ctx.acquire(inVisibilityBuffer, texture_usage::storage_read);
        ctx.acquire(inDiffuseSSS, texture_usage::storage_read);

        if (isHorizontal)
        {
            ctx.create(outDiffuseSSS,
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
            ctx.acquire(inShadedImage, texture_usage::storage_read);
            ctx.create(outShadedImage,
                {
                    .width = resolution.x,
                    .height = resolution.y,
                    .format = gpu::image_format::r16g16b16a16_sfloat,
                    .debugLabel = "Shaded Image (SSS)",
                },
                texture_usage::storage_write);
        }
    }

    void separable_sss::execute(const frame_graph_execute_context& ctx)
    {
        if (!passInstance)
        {
            return;
        }

        const auto resolution = ctx.access(inResolution);
        const u32 gx = round_up_div(resolution.x, 8u);
        const u32 gy = round_up_div(resolution.y, 8u);

        binding_table bindingTable;

        bindingTable.bind_buffers({
            {"b_CameraBuffer"_hsv, inCameraBuffer},
            {"b_InstanceTables"_hsv, inInstanceTables},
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
                {"t_InShadedImage"_hsv, inShadedImage},
                {"t_OutShadedImage"_hsv, outShadedImage},
            });
        }

        if (const auto pass = ctx.begin_pass(passInstance))
        {
            ctx.bind_descriptor_sets(bindingTable);
            ctx.dispatch_compute(gx, gy, 1);
            ctx.end_pass();
        }
    }
}
