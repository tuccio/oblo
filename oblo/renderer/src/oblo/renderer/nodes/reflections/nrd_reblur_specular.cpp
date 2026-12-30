#include <oblo/renderer/nodes/reflections/nrd_reblur_specular.hpp>

#include <oblo/core/utility.hpp>
#include <oblo/renderer/graph/node_common.hpp>

namespace oblo
{
    namespace
    {
        constexpr nrd::Identifier kReblurSpecularId = 0;

        vec2u get_reflections_resolution(vec2u fullRes, bool halfRes)
        {
            return halfRes ? vec2u{round_up_div(fullRes.x, 2u), round_up_div(fullRes.y, 2u)} : fullRes;
        }
    }

    void nrd_reblur_specular::init(const frame_graph_init_context& ctx)
    {
        const nrd::DenoiserDesc denoisers[] = {
            {
                .identifier = kReblurSpecularId,
                .denoiser = nrd::Denoiser::REBLUR_SPECULAR,
            },
        };

        runner.init(ctx.get_gpu(), denoisers);
    }

    void nrd_reblur_specular::build(const frame_graph_build_context& ctx)
    {
        if (!runner.is_initialized())
        {
            passInstance = {};
            hasPrevCamera = false;
            ctx.reroute(inReflections, outReflections);
            return;
        }

        const auto pass = ctx.empty_pass();
        passInstance = pass.get();

        const bool halfRes = ctx.access(inHalfRes);
        const vec2u resolution = get_reflections_resolution(ctx.access(inResolution), halfRes);

        pass.acquire(inReflections, texture_usage::shader_read);

        if (halfRes)
        {
            pass.acquire(inHalfViewZ, texture_usage::shader_read);
            pass.acquire(inHalfNormalRoughness, texture_usage::shader_read);
            pass.acquire(inHalfMotionVectors, texture_usage::shader_read);
        }
        else
        {
            pass.acquire(inViewZ, texture_usage::shader_read);
            pass.acquire(inNormalRoughness, texture_usage::shader_read);
            pass.acquire(inMotionVectors, texture_usage::shader_read);
        }

        pass.create(outReflections,
            {
                .width = resolution.x,
                .height = resolution.y,
                .format = gpu::image_format::r16g16b16a16_sfloat,
                .debugLabel = "RT Reflections Denoised",
            },
            texture_usage::storage_write);
    }

    void nrd_reblur_specular::execute(const frame_graph_execute_context& ctx)
    {
        if (!passInstance || !runner.is_initialized())
        {
            return;
        }

        if (const auto pass = ctx.begin_pass(passInstance))
        {
            const bool halfRes = ctx.access(inHalfRes);
            const vec2u resolution = get_reflections_resolution(ctx.access(inResolution), halfRes);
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

            const nrd::CommonSettings common = make_nrd_common_settings(resolution,
                cam.view,
                cam.projection,
                prevView,
                prevProjection,
                frameIndex,
                !hasPrevCamera,
                0.f,
                jitter,
                jitterPrev);

            runner.set_common_settings(common);

            const nrd::ReblurSettings reblur{
                .hitDistanceParameters =
                    {
                        .A = 10.f,
                        .B = 0.f,
                        .C = 1.f,
                    },
                .checkerboardMode = nrd::CheckerboardMode::OFF,
                .enableAntiFirefly = ctx.access(inEnableAntiFirefly),
            };

            runner.set_denoiser_settings(kReblurSpecularId, &reblur);

            const nrd_resource_binding bindings[] = {
                {nrd::ResourceType::IN_SPEC_RADIANCE_HITDIST, ctx.access(inReflections), texture_usage::shader_read},
                {nrd::ResourceType::IN_VIEWZ, ctx.access(halfRes ? inHalfViewZ : inViewZ), texture_usage::shader_read},
                {nrd::ResourceType::IN_NORMAL_ROUGHNESS,
                    ctx.access(halfRes ? inHalfNormalRoughness : inNormalRoughness),
                    texture_usage::shader_read},
                {nrd::ResourceType::IN_MV,
                    ctx.access(halfRes ? inHalfMotionVectors : inMotionVectors),
                    texture_usage::shader_read},
                {nrd::ResourceType::OUT_SPEC_RADIANCE_HITDIST,
                    ctx.access(outReflections),
                    texture_usage::storage_write},
            };

            const nrd::Identifier ids[] = {kReblurSpecularId};
            runner.execute(ctx.get_command_buffer(), ids, bindings, "NRD Reblur Specular");

            prevView = cam.view;
            prevProjection = cam.projection;
            hasPrevCamera = true;

            ctx.end_pass();
        }
    }
}
