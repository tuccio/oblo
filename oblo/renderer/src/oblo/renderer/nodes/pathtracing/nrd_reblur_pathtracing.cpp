#include <oblo/renderer/nodes/pathtracing/nrd_reblur_pathtracing.hpp>

#include <oblo/core/utility.hpp>
#include <oblo/renderer/draw/binding_table.hpp>
#include <oblo/renderer/draw/compute_pass_initializer.hpp>
#include <oblo/renderer/graph/node_common.hpp>

namespace oblo
{
    namespace
    {
        constexpr nrd::Identifier kReblurDiffuseSpecularId = 0;
    }

    void nrd_reblur_pathtracing::init(const frame_graph_init_context& ctx)
    {
        const nrd::DenoiserDesc denoisers[] = {
            {
                .identifier = kReblurDiffuseSpecularId,
                .denoiser = nrd::Denoiser::REBLUR_DIFFUSE_SPECULAR,
            },
        };

        runner.init(ctx.get_gpu(), denoisers);

        compositePass = ctx.register_compute_pass({
            .name = "Path-Tracing Composite",
            .shaderSourcePath = "./vulkan/shaders/pathtracing/pathtracing_composite.slang",
        });
    }

    void nrd_reblur_pathtracing::build(const frame_graph_build_context& ctx)
    {
        const vec2u resolution = ctx.access(inResolution);

        const auto denoisePass = ctx.empty_pass();
        denoisePassInstance = denoisePass.get();

        denoisePass.acquire(inDiffRadianceHitDist, texture_usage::shader_read);
        denoisePass.acquire(inSpecRadianceHitDist, texture_usage::shader_read);
        denoisePass.acquire(inViewZ, texture_usage::shader_read);
        denoisePass.acquire(inNormalRoughness, texture_usage::shader_read);
        denoisePass.acquire(inMotionVectors, texture_usage::shader_read);

        denoisePass.create(denoisedDiffRadiance,
            {
                .width = resolution.x,
                .height = resolution.y,
                .format = gpu::image_format::r16g16b16a16_sfloat,
            },
            texture_usage::storage_write);

        denoisePass.create(denoisedSpecRadiance,
            {
                .width = resolution.x,
                .height = resolution.y,
                .format = gpu::image_format::r16g16b16a16_sfloat,
            },
            texture_usage::storage_write);

        const auto compPass = ctx.compute_pass(compositePass, {});
        compositePassInstance = compPass.get();

        compPass.acquire(denoisedDiffRadiance, texture_usage::storage_read);
        compPass.acquire(denoisedSpecRadiance, texture_usage::storage_read);
        compPass.acquire(inAlbedo, texture_usage::storage_read);
        compPass.acquire(inEmissive, texture_usage::storage_read);

        compPass.create(outShadedImage,
            {
                .width = resolution.x,
                .height = resolution.y,
                .format = gpu::image_format::r16g16b16a16_sfloat,
            },
            texture_usage::storage_write);
    }

    void nrd_reblur_pathtracing::execute(const frame_graph_execute_context& ctx)
    {
        const vec2u resolution = ctx.access(inResolution);

        if (runner.is_initialized())
        {
            if (const auto pass = ctx.begin_pass(denoisePassInstance))
            {
                const camera_buffer& cam = ctx.access(inCamera);

                runner.resize(resolution);

                if (!hasPrevCamera)
                {
                    prevView = cam.view;
                    prevProjection = cam.projection;
                }

                const nrd::CommonSettings common = make_nrd_common_settings(resolution,
                    cam.view,
                    cam.projection,
                    prevView,
                    prevProjection,
                    ctx.get_current_frames_count(),
                    !hasPrevCamera,
                    ctx.access(inSplitScreen));

                runner.set_common_settings(common);

                const nrd::ReblurSettings reblur{
                    .hitDistanceParameters =
                        {
                            .A = 10.f,
                            .B = 0.f,
                            .C = 1.f,
                        },
                    .enableAntiFirefly = ctx.access(inEnableAntiFirefly),
                };

                runner.set_denoiser_settings(kReblurDiffuseSpecularId, &reblur);

                const nrd_resource_binding bindings[] = {
                    {nrd::ResourceType::IN_DIFF_RADIANCE_HITDIST,
                        ctx.access(inDiffRadianceHitDist),
                        texture_usage::shader_read},
                    {nrd::ResourceType::IN_SPEC_RADIANCE_HITDIST,
                        ctx.access(inSpecRadianceHitDist),
                        texture_usage::shader_read},
                    {nrd::ResourceType::IN_VIEWZ, ctx.access(inViewZ), texture_usage::shader_read},
                    {nrd::ResourceType::IN_NORMAL_ROUGHNESS, ctx.access(inNormalRoughness), texture_usage::shader_read},
                    {nrd::ResourceType::IN_MV, ctx.access(inMotionVectors), texture_usage::shader_read},
                    {nrd::ResourceType::OUT_DIFF_RADIANCE_HITDIST,
                        ctx.access(denoisedDiffRadiance),
                        texture_usage::storage_write},
                    {nrd::ResourceType::OUT_SPEC_RADIANCE_HITDIST,
                        ctx.access(denoisedSpecRadiance),
                        texture_usage::storage_write},
                };

                const nrd::Identifier ids[] = {kReblurDiffuseSpecularId};
                runner.execute(ctx.get_command_buffer(), ids, bindings, "NRD Reblur Diffuse+Specular");

                prevView = cam.view;
                prevProjection = cam.projection;
                hasPrevCamera = true;

                ctx.end_pass();
            }
        }

        if (const auto pass = ctx.begin_pass(compositePassInstance))
        {
            binding_table bindingTable;

            bindingTable.bind_textures({
                {"t_InDenoisedDiffRadiance"_hsv, denoisedDiffRadiance},
                {"t_InDenoisedSpecRadiance"_hsv, denoisedSpecRadiance},
                {"t_InAlbedo"_hsv, inAlbedo},
                {"t_InEmissive"_hsv, inEmissive},
                {"t_OutShadedImage"_hsv, outShadedImage},
            });

            ctx.bind_descriptor_sets(bindingTable);
            ctx.dispatch_compute(round_up_div(resolution.x, 8u), round_up_div(resolution.y, 8u), 1);

            ctx.end_pass();
        }
    }
}
