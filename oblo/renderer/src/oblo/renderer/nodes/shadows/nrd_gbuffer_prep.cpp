#include <oblo/renderer/nodes/shadows/nrd_gbuffer_prep.hpp>

#include <oblo/core/utility.hpp>
#include <oblo/math/vec2u.hpp>
#include <oblo/renderer/draw/binding_table.hpp>
#include <oblo/renderer/draw/compute_pass_initializer.hpp>
#include <oblo/renderer/graph/node_common.hpp>

namespace oblo
{
    void nrd_gbuffer_prep::init(const frame_graph_init_context& ctx)
    {
        prepPass = ctx.register_compute_pass({
            .name = "NRD G-Buffer Prep",
            .shaderSourcePath = "./vulkan/shaders/shadows/nrd_gbuffer_prep.slang",
        });
    }

    void nrd_gbuffer_prep::build(const frame_graph_build_context& ctx)
    {
        prepPassInstance = ctx.compute_pass(prepPass, {});

        ctx.acquire(inGBuffer0, texture_usage::storage_read);
        ctx.acquire(inGBuffer1, texture_usage::storage_read);
        ctx.acquire(inCameraBuffer, buffer_usage::uniform);

        const auto gbufferDesc = ctx.get_current_initializer(inGBuffer0);
        gbufferDesc.assert_value();

        ctx.create(outViewZ,
            {
                .width = gbufferDesc->width,
                .height = gbufferDesc->height,
                .format = gpu::image_format::r32_sfloat,
            },
            texture_usage::storage_write);

        ctx.create(outNormalRoughness,
            {
                .width = gbufferDesc->width,
                .height = gbufferDesc->height,
                .format = gpu::image_format::a2b10g10r10_unorm_pack32,
            },
            texture_usage::storage_write);
    }

    void nrd_gbuffer_prep::execute(const frame_graph_execute_context& ctx)
    {
        if (const auto pass = ctx.begin_pass(prepPassInstance))
        {
            const vec2u resolution = ctx.get_resolution(inGBuffer0);

            binding_table bindingTable;

            bindingTable.bind_buffers({
                {"b_CameraBuffer"_hsv, inCameraBuffer},
            });

            bindingTable.bind_textures({
                {"t_InGBuffer0"_hsv, inGBuffer0},
                {"t_InGBuffer1"_hsv, inGBuffer1},
                {"t_OutViewZ"_hsv, outViewZ},
                {"t_OutNormalRoughness"_hsv, outNormalRoughness},
            });

            ctx.bind_descriptor_sets(bindingTable);

            ctx.dispatch_compute(round_up_div(resolution.x, 8u), round_up_div(resolution.y, 8u), 1);

            ctx.end_pass();
        }
    }
}
