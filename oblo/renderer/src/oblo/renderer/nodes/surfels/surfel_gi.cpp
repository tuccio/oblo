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

    namespace
    {
        constexpr nrd::Identifier kReblurSurfelsId = 0;
    }

    void nrd_reblur_surfels::init(const frame_graph_init_context& ctx)
    {
        const nrd::DenoiserDesc denoisers[] = {
            {
                .identifier = kReblurSurfelsId,
                .denoiser = nrd::Denoiser::REBLUR_DIFFUSE,
            },
        };

        runner.init(ctx.get_gpu(), denoisers);

        packPass = ctx.register_compute_pass({
            .name = "Surfels GI NRD Pack",
            .shaderSourcePath = "./vulkan/shaders/surfels/surfel_gi_nrd_pack.slang",
        });

        unpackPass = ctx.register_compute_pass({
            .name = "Surfels GI NRD Unpack",
            .shaderSourcePath = "./vulkan/shaders/surfels/surfel_gi_nrd_unpack.slang",
        });
    }

    void nrd_reblur_surfels::build(const frame_graph_build_context& ctx)
    {
        const bool enabled = ctx.access(inEnabled);

        if (!enabled || !runner.is_initialized())
        {
            packPassInstance = {};
            denoisePassInstance = {};
            unpackPassInstance = {};
            hasPrevCamera = false;
            ctx.reroute(inSurfelGI, outSurfelGI);
            ctx.reroute(inSurfelGI, outValidation);
            return;
        }

        const vec2u resolution = ctx.access(inResolution);
        const vec2u halfRes{round_up_div(resolution.x, 2u), round_up_div(resolution.y, 2u)};

        packPassInstance = ctx.compute_pass(packPass, {});
        ctx.acquire(inSurfelGI, texture_usage::storage_read);
        ctx.acquire(inViewZ, texture_usage::shader_read);
        ctx.acquire(inNormalRoughness, texture_usage::shader_read);
        ctx.acquire(inMotionVectors, texture_usage::shader_read);

        ctx.create(packedRadianceHitDist,
            {
                .width = halfRes.x,
                .height = halfRes.y,
                .format = gpu::image_format::r16g16b16a16_sfloat,
                .debugLabel = "Surfels GI NRD Packed",
            },
            texture_usage::storage_write);

        ctx.create(halfViewZ,
            {
                .width = halfRes.x,
                .height = halfRes.y,
                .format = gpu::image_format::r32_sfloat,
            },
            texture_usage::storage_write);

        ctx.create(halfNormalRoughness,
            {
                .width = halfRes.x,
                .height = halfRes.y,
                .format = gpu::image_format::a2b10g10r10_unorm_pack32,
            },
            texture_usage::storage_write);

        ctx.create(halfMotionVectors,
            {
                .width = halfRes.x,
                .height = halfRes.y,
                .format = gpu::image_format::r16g16_sfloat,
            },
            texture_usage::storage_write);

        denoisePassInstance = ctx.empty_pass();
        ctx.acquire(packedRadianceHitDist, texture_usage::shader_read);
        ctx.acquire(halfViewZ, texture_usage::shader_read);
        ctx.acquire(halfNormalRoughness, texture_usage::shader_read);
        ctx.acquire(halfMotionVectors, texture_usage::shader_read);

        ctx.create(denoisedRadiance,
            {
                .width = halfRes.x,
                .height = halfRes.y,
                .format = gpu::image_format::r16g16b16a16_sfloat,
                .debugLabel = "Surfels GI NRD Denoised",
            },
            texture_usage::storage_write);

        ctx.create(outValidation,
            {
                .width = halfRes.x,
                .height = halfRes.y,
                .format = gpu::image_format::r8g8b8a8_unorm,
                .debugLabel = "Surfels GI NRD Validation",
            },
            texture_usage::storage_write);

        unpackPassInstance = ctx.compute_pass(unpackPass, {});
        ctx.acquire(inSurfelGI, texture_usage::storage_read);
        ctx.acquire(denoisedRadiance, texture_usage::storage_read);

        ctx.create(outSurfelGI,
            {
                .width = halfRes.x,
                .height = halfRes.y,
                .format = gpu::image_format::r16g16b16a16_sfloat,
                .debugLabel = "Surfels GI",
            },
            texture_usage::storage_write);
    }

    void nrd_reblur_surfels::execute(const frame_graph_execute_context& ctx)
    {
        if (!denoisePassInstance || !runner.is_initialized())
        {
            return;
        }

        const vec2u resolution = ctx.access(inResolution);
        const vec2u halfRes{round_up_div(resolution.x, 2u), round_up_div(resolution.y, 2u)};
        const u32 groupsX = round_up_div(halfRes.x, 8u);
        const u32 groupsY = round_up_div(halfRes.y, 8u);

        if (const auto pass = ctx.begin_pass(packPassInstance))
        {
            binding_table bindingTable;
            bindingTable.bind_textures({
                {"t_InSurfelGI"_hsv, inSurfelGI},
                {"t_InViewZ"_hsv, inViewZ},
                {"t_InNormalRoughness"_hsv, inNormalRoughness},
                {"t_InMotionVectors"_hsv, inMotionVectors},
                {"t_OutRadianceHitDist"_hsv, packedRadianceHitDist},
                {"t_OutHalfViewZ"_hsv, halfViewZ},
                {"t_OutHalfNormalRoughness"_hsv, halfNormalRoughness},
                {"t_OutHalfMotionVectors"_hsv, halfMotionVectors},
            });

            ctx.bind_descriptor_sets(bindingTable);
            ctx.dispatch_compute(groupsX, groupsY, 1);
            ctx.end_pass();
        }

        if (const auto pass = ctx.begin_pass(denoisePassInstance))
        {
            const camera_buffer& cam = ctx.access(inCamera);

            runner.resize(halfRes);

            if (!hasPrevCamera)
            {
                prevView = cam.view;
                prevProjection = cam.projection;
            }

            nrd::CommonSettings common = make_nrd_common_settings(halfRes,
                cam.view,
                cam.projection,
                prevView,
                prevProjection,
                ctx.get_current_frames_count(),
                !hasPrevCamera);

            {
                // This is a hack to work around #104
                // common.accumulationMode = nrd::AccumulationMode::RESTART;
                common.enableValidation = true;
            }

            runner.set_common_settings(common);

            const nrd::ReblurSettings reblur{
                .hitDistanceParameters =
                    {
                        .A = 10.f,
                        .B = 0.f,
                        .C = 1.f,
                    },
                .enableAntiFirefly = false,
            };

            runner.set_denoiser_settings(kReblurSurfelsId, &reblur);

            const nrd_resource_binding bindings[] = {
                {
                    nrd::ResourceType::IN_DIFF_RADIANCE_HITDIST,
                    ctx.access(packedRadianceHitDist),
                    texture_usage::shader_read,
                },
                {
                    nrd::ResourceType::IN_VIEWZ,
                    ctx.access(halfViewZ),
                    texture_usage::shader_read,
                },
                {
                    nrd::ResourceType::IN_NORMAL_ROUGHNESS,
                    ctx.access(halfNormalRoughness),
                    texture_usage::shader_read,
                },
                {
                    nrd::ResourceType::IN_MV,
                    ctx.access(halfMotionVectors),
                    texture_usage::shader_read,
                },
                {
                    nrd::ResourceType::OUT_DIFF_RADIANCE_HITDIST,
                    ctx.access(denoisedRadiance),
                    texture_usage::storage_write,
                },
                {
                    nrd::ResourceType::OUT_VALIDATION,
                    ctx.access(outValidation),
                    texture_usage::storage_write,
                },
            };

            const nrd::Identifier ids[] = {kReblurSurfelsId};
            runner.execute(ctx.get_command_buffer(), ids, bindings);

            prevView = cam.view;
            prevProjection = cam.projection;
            hasPrevCamera = true;

            ctx.end_pass();
        }

        if (const auto pass = ctx.begin_pass(unpackPassInstance))
        {
            binding_table bindingTable;
            bindingTable.bind_textures({
                {"t_InRawSurfelGI"_hsv, inSurfelGI},
                {"t_InDenoisedRadiance"_hsv, denoisedRadiance},
                {"t_OutSurfelGI"_hsv, outSurfelGI},
            });

            ctx.bind_descriptor_sets(bindingTable);
            ctx.dispatch_compute(groupsX, groupsY, 1);
            ctx.end_pass();
        }
    }
}
