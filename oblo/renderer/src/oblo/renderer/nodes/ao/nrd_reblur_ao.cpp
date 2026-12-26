#include <oblo/renderer/nodes/ao/nrd_reblur_ao.hpp>

#include <oblo/core/utility.hpp>
#include <oblo/renderer/graph/node_common.hpp>

namespace oblo
{
    namespace
    {
        constexpr nrd::Identifier kReblurAoId = 0;

        vec2u get_ao_resolution(vec2u fullRes, bool halfRes)
        {
            return halfRes ? vec2u{round_up_div(fullRes.x, 2u), round_up_div(fullRes.y, 2u)} : fullRes;
        }
    }

    void nrd_reblur_ao::init(const frame_graph_init_context& ctx)
    {
        const nrd::DenoiserDesc denoisers[] = {
            {
                .identifier = kReblurAoId,
                .denoiser = nrd::Denoiser::REBLUR_DIFFUSE_OCCLUSION,
            },
        };

        runner.init(ctx.get_gpu(), denoisers);
    }

    void nrd_reblur_ao::build(const frame_graph_build_context& ctx)
    {
        const auto pass = ctx.empty_pass();
        passInstance = pass.get();

        const bool halfRes = ctx.access(inHalfRes);
        const vec2u resolution = get_ao_resolution(ctx.access(inResolution), halfRes);

        pass.acquire(inHitDist, texture_usage::shader_read);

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

        pass.create(outAO,
            {
                .width = resolution.x,
                .height = resolution.y,
                .format = gpu::image_format::r8_unorm,
            },
            texture_usage::storage_write);
    }

    void nrd_reblur_ao::execute(const frame_graph_execute_context& ctx)
    {
        if (!runner.is_initialized())
        {
            return;
        }

        if (const auto pass = ctx.begin_pass(passInstance))
        {
            const bool halfRes = ctx.access(inHalfRes);
            const vec2u resolution = get_ao_resolution(ctx.access(inResolution), halfRes);
            const camera_buffer& cam = ctx.access(inCamera);
            const f32 maxDistance = ctx.access(inMaxDistance);

            runner.resize(resolution);

            if (!hasPrevCamera)
            {
                prevView = cam.view;
                prevProjection = cam.projection;
            }

            const u32 frameIndex = ctx.get_current_frames_count();
            const vec2 jitter = make_nrd_half_res_jitter(frameIndex, halfRes);
            const vec2 jitterPrev =
                hasPrevCamera ? make_nrd_half_res_jitter(frameIndex - 1u, halfRes) : jitter;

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
                        .A = maxDistance > 0.f ? maxDistance : 1.f,
                        .B = 0.f,
                        .C = 1.f,
                    },
                .maxStabilizedFrameNum = nrd::REBLUR_MAX_HISTORY_FRAME_NUM,
                .fastHistoryClampingSigmaScale = 1.1f,
                .diffusePrepassBlurRadius = 30.f,
                .checkerboardMode = nrd::CheckerboardMode::OFF,
                .enableAntiFirefly = false,
            };

            runner.set_denoiser_settings(kReblurAoId, &reblur);

            const nrd_resource_binding bindings[] = {
                {nrd::ResourceType::IN_DIFF_HITDIST, ctx.access(inHitDist), texture_usage::shader_read},
                {nrd::ResourceType::IN_VIEWZ,
                    ctx.access(halfRes ? inHalfViewZ : inViewZ),
                    texture_usage::shader_read},
                {nrd::ResourceType::IN_NORMAL_ROUGHNESS,
                    ctx.access(halfRes ? inHalfNormalRoughness : inNormalRoughness),
                    texture_usage::shader_read},
                {nrd::ResourceType::IN_MV,
                    ctx.access(halfRes ? inHalfMotionVectors : inMotionVectors),
                    texture_usage::shader_read},
                {nrd::ResourceType::OUT_DIFF_HITDIST, ctx.access(outAO), texture_usage::storage_write},
            };

            const nrd::Identifier ids[] = {kReblurAoId};
            runner.execute(ctx.get_command_buffer(), ids, bindings, "NRD Reblur AO");

            prevView = cam.view;
            prevProjection = cam.projection;
            hasPrevCamera = true;

            ctx.end_pass();
        }
    }
}
