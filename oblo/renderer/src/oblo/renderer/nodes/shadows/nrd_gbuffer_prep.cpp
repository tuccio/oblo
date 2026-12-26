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

        const bool wantViewZ = ctx.is_active_output(outViewZ);
        const bool wantNormalRoughness = ctx.is_active_output(outNormalRoughness);
        const bool wantHalfViewZ = ctx.is_active_output(outHalfViewZ);
        const bool wantHalfNormalRoughness = ctx.is_active_output(outHalfNormalRoughness);
        const bool wantHalfMotionVectors = ctx.is_active_output(outHalfMotionVectors);

        if (halfRes)
        {
            writeViewZ = wantViewZ;
            writeNormalRoughness = wantNormalRoughness;
            writeHalfViewZ = wantHalfViewZ;
            writeHalfNormalRoughness = wantHalfNormalRoughness;
            writeHalfMotionVectors = wantHalfMotionVectors;
        }
        else
        {
            writeViewZ = wantViewZ || wantHalfViewZ;
            writeNormalRoughness = wantNormalRoughness || wantHalfNormalRoughness;
            writeHalfViewZ = false;
            writeHalfNormalRoughness = false;
            writeHalfMotionVectors = false;
        }

        const bool needViewZ = writeViewZ || writeHalfViewZ;
        const bool needNormalRoughness = writeNormalRoughness || writeHalfNormalRoughness;
        const bool needHalf = writeHalfViewZ || writeHalfNormalRoughness || writeHalfMotionVectors;

        if (!needViewZ && !needNormalRoughness && !writeHalfMotionVectors)
        {
            prepPassInstance = {};

            if (!halfRes && wantHalfMotionVectors)
            {
                ctx.reroute(inMotionVectors, outHalfMotionVectors);
            }

            return;
        }

        string_builder outViewZDefine;
        string_builder outNormalRoughnessDefine;
        string_builder outHalfViewZDefine;
        string_builder outHalfNormalRoughnessDefine;
        string_builder outHalfMvDefine;

        outViewZDefine.format("OUT_VIEWZ {}", u32{writeViewZ});
        outNormalRoughnessDefine.format("OUT_NORMAL_ROUGHNESS {}", u32{writeNormalRoughness});
        outHalfViewZDefine.format("OUT_HALF_VIEWZ {}", u32{writeHalfViewZ});
        outHalfNormalRoughnessDefine.format("OUT_HALF_NORMAL_ROUGHNESS {}", u32{writeHalfNormalRoughness});
        outHalfMvDefine.format("OUT_HALF_MV {}", u32{writeHalfMotionVectors});

        const hashed_string_view defines[] = {
            outViewZDefine.as<hashed_string_view>(),
            outNormalRoughnessDefine.as<hashed_string_view>(),
            outHalfViewZDefine.as<hashed_string_view>(),
            outHalfNormalRoughnessDefine.as<hashed_string_view>(),
            outHalfMvDefine.as<hashed_string_view>(),
        };

        const auto pass = ctx.compute_pass(prepPass, {.defines = defines});
        prepPassInstance = pass.get();

        if (needViewZ)
        {
            pass.acquire(inDepthBuffer, texture_usage::shader_read);
            pass.acquire(inCameraBuffer, buffer_usage::uniform);
        }

        if (needNormalRoughness)
        {
            pass.acquire(inGBuffer1, texture_usage::storage_read);
            pass.acquire(inVisibilityBuffer, texture_usage::storage_read);
            acquire_instance_tables(ctx, pass, inInstanceTables, inInstanceBuffers, buffer_usage::storage_read);
        }

        if (writeHalfMotionVectors)
        {
            pass.acquire(inMotionVectors, texture_usage::shader_read);
        }

        const auto refInitializer = ctx.get_current_initializer(
            needViewZ ? inDepthBuffer : (needNormalRoughness ? inGBuffer1 : inMotionVectors));
        refInitializer.assert_value();

        const u32 width = refInitializer->width;
        const u32 height = refInitializer->height;

        if (writeViewZ)
        {
            pass.create(outViewZ,
                {
                    .width = width,
                    .height = height,
                    .format = gpu::image_format::r32_sfloat,
                },
                texture_usage::storage_write);
        }

        if (writeNormalRoughness)
        {
            pass.create(outNormalRoughness,
                {
                    .width = width,
                    .height = height,
                    .format = gpu::image_format::a2b10g10r10_unorm_pack32,
                },
                texture_usage::storage_write);
        }

        if (needHalf)
        {
            const u32 halfWidth = round_up_div(width, 2u);
            const u32 halfHeight = round_up_div(height, 2u);

            if (writeHalfViewZ)
            {
                pass.create(outHalfViewZ,
                    {
                        .width = halfWidth,
                        .height = halfHeight,
                        .format = gpu::image_format::r32_sfloat,
                    },
                    texture_usage::storage_write);
            }

            if (writeHalfNormalRoughness)
            {
                pass.create(outHalfNormalRoughness,
                    {
                        .width = halfWidth,
                        .height = halfHeight,
                        .format = gpu::image_format::a2b10g10r10_unorm_pack32,
                    },
                    texture_usage::storage_write);
            }

            if (writeHalfMotionVectors)
            {
                pass.create(outHalfMotionVectors,
                    {
                        .width = halfWidth,
                        .height = halfHeight,
                        .format = gpu::image_format::r16g16_sfloat,
                    },
                    texture_usage::storage_write);
            }
        }
        else if (!halfRes)
        {
            if (wantHalfViewZ)
            {
                ctx.reroute(outViewZ, outHalfViewZ);
            }

            if (wantHalfNormalRoughness)
            {
                ctx.reroute(outNormalRoughness, outHalfNormalRoughness);
            }

            if (wantHalfMotionVectors)
            {
                ctx.reroute(inMotionVectors, outHalfMotionVectors);
            }
        }
    }

    void nrd_gbuffer_prep::execute(const frame_graph_execute_context& ctx)
    {
        if (!prepPassInstance)
        {
            return;
        }

        if (const auto pass = ctx.begin_pass(prepPassInstance))
        {
            const bool needViewZ = writeViewZ || writeHalfViewZ;
            const bool needNormalRoughness = writeNormalRoughness || writeHalfNormalRoughness;
            const bool needHalf = writeHalfViewZ || writeHalfNormalRoughness || writeHalfMotionVectors;

            const vec2u resolution =
                ctx.get_resolution(needViewZ ? inDepthBuffer : (needNormalRoughness ? inGBuffer1 : inMotionVectors));

            binding_table bindingTable;

            if (needViewZ)
            {
                bindingTable.bind_buffers({
                    {"b_CameraBuffer"_hsv, inCameraBuffer},
                });

                bindingTable.bind_textures({
                    {"t_InDepthBuffer"_hsv, inDepthBuffer},
                });
            }

            if (needNormalRoughness)
            {
                bindingTable.bind_buffers({
                    {"b_InstanceTables"_hsv, inInstanceTables},
                });

                bindingTable.bind_textures({
                    {"t_InGBuffer1"_hsv, inGBuffer1},
                    {"t_InVisibilityBuffer"_hsv, inVisibilityBuffer},
                });
            }

            if (writeViewZ)
            {
                bindingTable.bind_textures({
                    {"t_OutViewZ"_hsv, outViewZ},
                });
            }

            if (writeNormalRoughness)
            {
                bindingTable.bind_textures({
                    {"t_OutNormalRoughness"_hsv, outNormalRoughness},
                });
            }

            if (writeHalfViewZ)
            {
                bindingTable.bind_textures({
                    {"t_OutHalfViewZ"_hsv, outHalfViewZ},
                });
            }

            if (writeHalfNormalRoughness)
            {
                bindingTable.bind_textures({
                    {"t_OutHalfNormalRoughness"_hsv, outHalfNormalRoughness},
                });
            }

            if (writeHalfMotionVectors)
            {
                bindingTable.bind_textures({
                    {"t_InMotionVectors"_hsv, inMotionVectors},
                    {"t_OutHalfMotionVectors"_hsv, outHalfMotionVectors},
                });
            }

            ctx.bind_descriptor_sets(bindingTable);

            if (needHalf)
            {
                const u32 frameIndex = ctx.get_current_frames_count();
                ctx.push_constants(gpu::shader_stage::compute, 0, as_bytes(span{&frameIndex, 1}));
            }

            ctx.dispatch_compute(round_up_div(resolution.x, 8u), round_up_div(resolution.y, 8u), 1);

            ctx.end_pass();
        }
    }
}
