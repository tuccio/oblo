#include <oblo/renderer/nodes/shadows/nrd_gbuffer_prep.hpp>

#include <oblo/core/string/string_builder.hpp>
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
        const bool halfRes = ctx.access(inHalfRes);

        string_builder halfResDefine;
        halfResDefine.format("HALF_RES {}", u32{halfRes});

        const hashed_string_view defines[] = {halfResDefine.as<hashed_string_view>()};

        prepPassInstance = ctx.compute_pass(prepPass, {.defines = defines});

        ctx.acquire(inDepthBuffer, texture_usage::shader_read);
        ctx.acquire(inGBuffer1, texture_usage::storage_read);
        ctx.acquire(inCameraBuffer, buffer_usage::uniform);

        const auto gbufferDesc = ctx.get_current_initializer(inDepthBuffer);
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

        if (halfRes)
        {
            ctx.create(outHalfViewZ,
                {
                    .width = round_up_div(gbufferDesc->width, 2u),
                    .height = round_up_div(gbufferDesc->height, 2u),
                    .format = gpu::image_format::r32_sfloat,
                },
                texture_usage::storage_write);

            ctx.create(outHalfNormalRoughness,
                {
                    .width = round_up_div(gbufferDesc->width, 2u),
                    .height = round_up_div(gbufferDesc->height, 2u),
                    .format = gpu::image_format::a2b10g10r10_unorm_pack32,
                },
                texture_usage::storage_write);
        }
        else
        {
            ctx.reroute(outViewZ, outHalfViewZ);
            ctx.reroute(outNormalRoughness, outHalfNormalRoughness);
        }
    }

    void nrd_gbuffer_prep::execute(const frame_graph_execute_context& ctx)
    {
        if (const auto pass = ctx.begin_pass(prepPassInstance))
        {
            const vec2u resolution = ctx.get_resolution(inDepthBuffer);
            const bool halfRes = ctx.access(inHalfRes);

            binding_table bindingTable;

            bindingTable.bind_buffers({
                {"b_CameraBuffer"_hsv, inCameraBuffer},
            });

            bindingTable.bind_textures({
                {"t_InDepthBuffer"_hsv, inDepthBuffer},
                {"t_InGBuffer1"_hsv, inGBuffer1},
                {"t_OutViewZ"_hsv, outViewZ},
                {"t_OutNormalRoughness"_hsv, outNormalRoughness},
            });

            if (halfRes)
            {
                bindingTable.bind_textures({
                    {"t_OutHalfViewZ"_hsv, outHalfViewZ},
                    {"t_OutHalfNormalRoughness"_hsv, outHalfNormalRoughness},
                });
            }

            const u32 frameIndex = ctx.get_current_frames_count();

            ctx.bind_descriptor_sets(bindingTable);
            ctx.push_constants(gpu::shader_stage::compute, 0, as_bytes(span{&frameIndex, 1}));

            ctx.dispatch_compute(round_up_div(resolution.x, 8u), round_up_div(resolution.y, 8u), 1);

            ctx.end_pass();
        }
    }
}
