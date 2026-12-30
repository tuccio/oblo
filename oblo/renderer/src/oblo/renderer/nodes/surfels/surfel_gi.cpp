#include <oblo/renderer/nodes/surfels/surfel_gi.hpp>

#include <oblo/core/string/string_builder.hpp>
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
        const bool halfRes = ctx.access(inHalfRes);

        string_builder halfResDefine;
        halfResDefine.format("HALF_RES {}", u32{halfRes});

        const hashed_string_view defines[] = {halfResDefine.as<hashed_string_view>()};

        const auto pass = ctx.compute_pass(giPass, {.defines = defines});
        giPassInstance = pass.get();

        const auto resolution = ctx.access(inResolution);
        const vec2u outRes =
            halfRes ? vec2u{round_up_div(resolution.x, 2u), round_up_div(resolution.y, 2u)} : resolution;

        pass.acquire(inCameraBuffer, buffer_usage::uniform);
        pass.acquire(inDepthBuffer, texture_usage::shader_read);
        pass.acquire(inGBuffer1, texture_usage::storage_read);

        pass.acquire(inSurfelsGrid, buffer_usage::storage_read);
        pass.acquire(inSurfelsGridHeader, buffer_usage::storage_read);
        pass.acquire(inSurfelsGridData, buffer_usage::storage_read);
        pass.acquire(inSurfelsGridHashMap, buffer_usage::storage_read);
        pass.acquire(inSurfelsData, buffer_usage::storage_read);
        pass.acquire(inSurfelsLightingData, buffer_usage::storage_read);
        pass.acquire(inOutSurfelsLastUsage, buffer_usage::storage_write);

        pass.create(outSurfelGI,
            {
                .width = outRes.x,
                .height = outRes.y,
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
            const bool halfRes = ctx.access(inHalfRes);
            const auto resolution = ctx.access(inResolution);
            const vec2u dispatchRes = halfRes ? vec2u{round_up_div(resolution.x, 2u), round_up_div(resolution.y, 2u)}
                                              : vec2u{round_up_div(resolution.x, 2u), resolution.y};
            const u32 frameIndex = ctx.get_current_frames_count();

            ctx.bind_descriptor_sets(bindingTable);
            ctx.push_constants(gpu::shader_stage::compute, 0, as_bytes(span{&frameIndex, 1}));

            ctx.dispatch_compute(round_up_div(dispatchRes.x, 8u), round_up_div(dispatchRes.y, 8u), 1);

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

        const bool halfRes = ctx.access(inHalfRes);
        const vec2u fullRes = ctx.access(inResolution);
        const vec2u resolution = halfRes ? vec2u{round_up_div(fullRes.x, 2u), round_up_div(fullRes.y, 2u)} : fullRes;

        string_builder halfResDefine;
        halfResDefine.format("HALF_RES {}", u32{halfRes});

        const hashed_string_view packDefines[] = {halfResDefine.as<hashed_string_view>()};

        const auto pack = ctx.compute_pass(packPass, {.defines = packDefines});
        packPassInstance = pack.get();
        pack.acquire(inSurfelGI, texture_usage::storage_read);

        pack.create(packedRadianceHitDist,
            {
                .width = resolution.x,
                .height = resolution.y,
                .format = gpu::image_format::r16g16b16a16_sfloat,
                .debugLabel = "Surfels GI NRD Packed",
            },
            texture_usage::storage_write);

        const auto denoise = ctx.empty_pass();
        denoisePassInstance = denoise.get();
        denoise.acquire(packedRadianceHitDist, texture_usage::shader_read);
        denoise.acquire(inViewZ, texture_usage::shader_read);
        denoise.acquire(inNormalRoughness, texture_usage::shader_read);
        denoise.acquire(inMotionVectors, texture_usage::shader_read);

        denoise.create(denoisedRadiance,
            {
                .width = resolution.x,
                .height = resolution.y,
                .format = gpu::image_format::r16g16b16a16_sfloat,
                .debugLabel = "Surfels GI NRD Denoised",
            },
            texture_usage::storage_write);

        denoise.create(outValidation,
            {
                .width = resolution.x,
                .height = resolution.y,
                .format = gpu::image_format::r8g8b8a8_unorm,
                .debugLabel = "Surfels GI NRD Validation",
            },
            texture_usage::storage_write);

        const auto unpack = ctx.compute_pass(unpackPass, {});
        unpackPassInstance = unpack.get();
        unpack.acquire(denoisedRadiance, texture_usage::storage_read);

        unpack.create(outSurfelGI,
            {
                .width = resolution.x,
                .height = resolution.y,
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

        const bool halfRes = ctx.access(inHalfRes);
        const vec2u fullRes = ctx.access(inResolution);
        const vec2u resolution = halfRes ? vec2u{round_up_div(fullRes.x, 2u), round_up_div(fullRes.y, 2u)} : fullRes;
        const vec2u packedRes = halfRes ? resolution : vec2u{round_up_div(resolution.x, 2u), resolution.y};
        const u32 packGroupsX = round_up_div(packedRes.x, 8u);
        const u32 packGroupsY = round_up_div(packedRes.y, 8u);
        const u32 groupsX = round_up_div(resolution.x, 8u);
        const u32 groupsY = round_up_div(resolution.y, 8u);

        if (const auto pass = ctx.begin_pass(packPassInstance))
        {
            binding_table bindingTable;
            bindingTable.bind_textures({
                {"t_InSurfelGI"_hsv, inSurfelGI},
                {"t_OutRadianceHitDist"_hsv, packedRadianceHitDist},
            });

            ctx.bind_descriptor_sets(bindingTable);
            ctx.dispatch_compute(packGroupsX, packGroupsY, 1);
            ctx.end_pass();
        }

        if (const auto pass = ctx.begin_pass(denoisePassInstance))
        {
            const camera_buffer& cam = ctx.access(inCamera);

            runner.resize(resolution);

            if (!hasPrevCamera)
            {
                prevView = cam.view;
                prevProjection = cam.projection;
            }

            const u32 frameIndex = ctx.get_current_frames_count();
            const vec2 jitter = make_nrd_half_res_jitter(frameIndex, halfRes);
            const vec2 jitterPrev = hasPrevCamera ? make_nrd_half_res_jitter(frameIndex - 1u, halfRes) : jitter;

            nrd::CommonSettings common = make_nrd_common_settings(resolution,
                cam.view,
                cam.projection,
                prevView,
                prevProjection,
                frameIndex,
                !hasPrevCamera,
                0.f,
                jitter,
                jitterPrev);

            {
                // This is a hack to work around #104
                // common.accumulationMode = nrd::AccumulationMode::RESTART;
                common.enableValidation = false;
            }

            runner.set_common_settings(common);

            const nrd::ReblurSettings reblur{
                .hitDistanceParameters =
                    {
                        .A = 10.f,
                        .B = 0.f,
                        .C = 1.f,
                    },
                .checkerboardMode = halfRes ? nrd::CheckerboardMode::OFF : nrd::CheckerboardMode::BLACK,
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
                    ctx.access(inViewZ),
                    texture_usage::shader_read,
                },
                {
                    nrd::ResourceType::IN_NORMAL_ROUGHNESS,
                    ctx.access(inNormalRoughness),
                    texture_usage::shader_read,
                },
                {
                    nrd::ResourceType::IN_MV,
                    ctx.access(inMotionVectors),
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
            runner.execute(ctx.get_command_buffer(), ids, bindings, "NRD Reblur Surfels GI");

            prevView = cam.view;
            prevProjection = cam.projection;
            hasPrevCamera = true;

            ctx.end_pass();
        }

        if (const auto pass = ctx.begin_pass(unpackPassInstance))
        {
            binding_table bindingTable;
            bindingTable.bind_textures({
                {"t_InDenoisedRadiance"_hsv, denoisedRadiance},
                {"t_OutSurfelGI"_hsv, outSurfelGI},
            });

            ctx.bind_descriptor_sets(bindingTable);
            ctx.dispatch_compute(groupsX, groupsY, 1);
            ctx.end_pass();
        }
    }

    namespace
    {
        constexpr nrd::Identifier kReblurSurfelsSpecularId = 0;
    }

    void nrd_reblur_surfels_specular::init(const frame_graph_init_context& ctx)
    {
        const nrd::DenoiserDesc denoisers[] = {
            {
                .identifier = kReblurSurfelsSpecularId,
                .denoiser = nrd::Denoiser::REBLUR_DIFFUSE_SPECULAR,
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

    void nrd_reblur_surfels_specular::build(const frame_graph_build_context& ctx)
    {
        if (!runner.is_initialized())
        {
            packPassInstance = {};
            denoisePassInstance = {};
            unpackPassInstance = {};
            hasPrevCamera = false;
            ctx.reroute(inSurfelGI, outSurfelGI);
            ctx.reroute(inSurfelGI, outValidation);
            ctx.reroute(inReflections, outReflections);
            return;
        }

        const bool giEnabled = ctx.access(inGIDenoiseEnabled);
        const bool halfRes = ctx.access(inHalfRes);
        const vec2u fullRes = ctx.access(inResolution);
        const vec2u resolution = halfRes ? vec2u{round_up_div(fullRes.x, 2u), round_up_div(fullRes.y, 2u)} : fullRes;

        string_builder halfResDefine;
        halfResDefine.format("HALF_RES {}", u32{halfRes});

        const hashed_string_view packDefines[] = {halfResDefine.as<hashed_string_view>()};

        const auto pack = ctx.compute_pass(packPass, {.defines = packDefines});
        packPassInstance = pack.get();
        pack.acquire(inSurfelGI, texture_usage::storage_read);

        pack.create(packedRadianceHitDist,
            {
                .width = resolution.x,
                .height = resolution.y,
                .format = gpu::image_format::r16g16b16a16_sfloat,
                .debugLabel = "Surfels GI NRD Packed",
            },
            texture_usage::storage_write);

        const auto denoise = ctx.empty_pass();
        denoisePassInstance = denoise.get();
        denoise.acquire(packedRadianceHitDist, texture_usage::shader_read);
        denoise.acquire(inReflections, texture_usage::shader_read);

        if (halfRes)
        {
            denoise.acquire(inHalfViewZ, texture_usage::shader_read);
            denoise.acquire(inHalfNormalRoughness, texture_usage::shader_read);
            denoise.acquire(inHalfMotionVectors, texture_usage::shader_read);
        }
        else
        {
            denoise.acquire(inViewZ, texture_usage::shader_read);
            denoise.acquire(inNormalRoughness, texture_usage::shader_read);
            denoise.acquire(inMotionVectors, texture_usage::shader_read);
        }

        denoise.create(denoisedDiffRadiance,
            {
                .width = resolution.x,
                .height = resolution.y,
                .format = gpu::image_format::r16g16b16a16_sfloat,
                .debugLabel = "Surfels GI NRD Denoised",
            },
            texture_usage::storage_write);

        denoise.create(outReflections,
            {
                .width = resolution.x,
                .height = resolution.y,
                .format = gpu::image_format::r16g16b16a16_sfloat,
                .debugLabel = "RT Reflections Denoised",
            },
            texture_usage::storage_write);

        denoise.create(outValidation,
            {
                .width = resolution.x,
                .height = resolution.y,
                .format = gpu::image_format::r8g8b8a8_unorm,
                .debugLabel = "Surfels GI NRD Validation",
            },
            texture_usage::storage_write);

        if (giEnabled)
        {
            const auto unpack = ctx.compute_pass(unpackPass, {});
            unpackPassInstance = unpack.get();
            unpack.acquire(denoisedDiffRadiance, texture_usage::storage_read);

            unpack.create(outSurfelGI,
                {
                    .width = resolution.x,
                    .height = resolution.y,
                    .format = gpu::image_format::r16g16b16a16_sfloat,
                    .debugLabel = "Surfels GI",
                },
                texture_usage::storage_write);
        }
        else
        {
            unpackPassInstance = {};
            ctx.reroute(inSurfelGI, outSurfelGI);
        }
    }

    void nrd_reblur_surfels_specular::execute(const frame_graph_execute_context& ctx)
    {
        if (!denoisePassInstance || !runner.is_initialized())
        {
            return;
        }

        const bool halfRes = ctx.access(inHalfRes);
        const vec2u fullRes = ctx.access(inResolution);
        const vec2u resolution = halfRes ? vec2u{round_up_div(fullRes.x, 2u), round_up_div(fullRes.y, 2u)} : fullRes;
        const vec2u packedRes = halfRes ? resolution : vec2u{round_up_div(resolution.x, 2u), resolution.y};
        const u32 packGroupsX = round_up_div(packedRes.x, 8u);
        const u32 packGroupsY = round_up_div(packedRes.y, 8u);
        const u32 groupsX = round_up_div(resolution.x, 8u);
        const u32 groupsY = round_up_div(resolution.y, 8u);

        if (const auto pass = ctx.begin_pass(packPassInstance))
        {
            binding_table bindingTable;
            bindingTable.bind_textures({
                {"t_InSurfelGI"_hsv, inSurfelGI},
                {"t_OutRadianceHitDist"_hsv, packedRadianceHitDist},
            });

            ctx.bind_descriptor_sets(bindingTable);
            ctx.dispatch_compute(packGroupsX, packGroupsY, 1);
            ctx.end_pass();
        }

        if (const auto pass = ctx.begin_pass(denoisePassInstance))
        {
            const camera_buffer& cam = ctx.access(inCamera);

            runner.resize(resolution);

            if (!hasPrevCamera)
            {
                prevView = cam.view;
                prevProjection = cam.projection;
            }

            const u32 frameIndex = ctx.get_current_frames_count();
            const vec2 jitter = make_nrd_half_res_jitter(frameIndex, halfRes);
            const vec2 jitterPrev = hasPrevCamera ? make_nrd_half_res_jitter(frameIndex - 1u, halfRes) : jitter;

            nrd::CommonSettings common = make_nrd_common_settings(resolution,
                cam.view,
                cam.projection,
                prevView,
                prevProjection,
                frameIndex,
                !hasPrevCamera,
                0.f,
                jitter,
                jitterPrev);

            common.enableValidation = false;

            runner.set_common_settings(common);

            const nrd::ReblurSettings reblur{
                .hitDistanceParameters =
                    {
                        .A = 10.f,
                        .B = 0.f,
                        .C = 1.f,
                    },
                .checkerboardMode = halfRes ? nrd::CheckerboardMode::OFF : nrd::CheckerboardMode::BLACK,
                .enableAntiFirefly = ctx.access(inEnableAntiFirefly),
            };

            runner.set_denoiser_settings(kReblurSurfelsSpecularId, &reblur);

            const nrd_resource_binding bindings[] = {
                {
                    nrd::ResourceType::IN_DIFF_RADIANCE_HITDIST,
                    ctx.access(packedRadianceHitDist),
                    texture_usage::shader_read,
                },
                {
                    nrd::ResourceType::IN_SPEC_RADIANCE_HITDIST,
                    ctx.access(inReflections),
                    texture_usage::shader_read,
                },
                {
                    nrd::ResourceType::IN_VIEWZ,
                    ctx.access(halfRes ? inHalfViewZ : inViewZ),
                    texture_usage::shader_read,
                },
                {
                    nrd::ResourceType::IN_NORMAL_ROUGHNESS,
                    ctx.access(halfRes ? inHalfNormalRoughness : inNormalRoughness),
                    texture_usage::shader_read,
                },
                {
                    nrd::ResourceType::IN_MV,
                    ctx.access(halfRes ? inHalfMotionVectors : inMotionVectors),
                    texture_usage::shader_read,
                },
                {
                    nrd::ResourceType::OUT_DIFF_RADIANCE_HITDIST,
                    ctx.access(denoisedDiffRadiance),
                    texture_usage::storage_write,
                },
                {
                    nrd::ResourceType::OUT_SPEC_RADIANCE_HITDIST,
                    ctx.access(outReflections),
                    texture_usage::storage_write,
                },
                {
                    nrd::ResourceType::OUT_VALIDATION,
                    ctx.access(outValidation),
                    texture_usage::storage_write,
                },
            };

            const nrd::Identifier ids[] = {kReblurSurfelsSpecularId};
            runner.execute(ctx.get_command_buffer(), ids, bindings, "NRD Reblur Surfels GI + Specular");

            prevView = cam.view;
            prevProjection = cam.projection;
            hasPrevCamera = true;

            ctx.end_pass();
        }

        if (unpackPassInstance)
        {
            if (const auto pass = ctx.begin_pass(unpackPassInstance))
            {
                binding_table bindingTable;
                bindingTable.bind_textures({
                    {"t_InDenoisedRadiance"_hsv, denoisedDiffRadiance},
                    {"t_OutSurfelGI"_hsv, outSurfelGI},
                });

                ctx.bind_descriptor_sets(bindingTable);
                ctx.dispatch_compute(groupsX, groupsY, 1);
                ctx.end_pass();
            }
        }
    }
}
