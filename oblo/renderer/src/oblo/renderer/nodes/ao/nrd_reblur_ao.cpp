#include <oblo/renderer/nodes/ao/nrd_reblur_ao.hpp>

#include <oblo/core/utility.hpp>
#include <oblo/renderer/graph/node_common.hpp>

namespace oblo
{
    namespace
    {
        constexpr nrd::Identifier kReblurAoId = 0;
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
        passInstance = ctx.empty_pass();

        const vec2u resolution = ctx.access(inResolution);

        ctx.acquire(inHitDist, texture_usage::shader_read);
        ctx.acquire(inViewZ, texture_usage::shader_read);
        ctx.acquire(inNormalRoughness, texture_usage::shader_read);
        ctx.acquire(inMotionVectors, texture_usage::shader_read);

        ctx.create(outAO,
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
            const vec2u resolution = ctx.access(inResolution);
            const camera_buffer& cam = ctx.access(inCamera);
            const f32 maxDistance = ctx.access(inMaxDistance);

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
                !hasPrevCamera);

            runner.set_common_settings(common);

            const nrd::ReblurSettings reblur{
                .hitDistanceParameters =
                    {
                        .A = maxDistance > 0.f ? maxDistance : 1.f,
                        .B = 0.f,
                        .C = 1.f,
                    },
                .maxStabilizedFrameNum = 0,
                .fastHistoryClampingSigmaScale = 1.1f,
                .diffusePrepassBlurRadius = 0.f,
                .checkerboardMode = halfRes ? nrd::CheckerboardMode::BLACK : nrd::CheckerboardMode::OFF,
                .enableAntiFirefly = false,
            };

            runner.set_denoiser_settings(kReblurAoId, &reblur);

            const nrd_resource_binding bindings[] = {
                {nrd::ResourceType::IN_DIFF_HITDIST, ctx.access(inHitDist), texture_usage::shader_read},
                {nrd::ResourceType::IN_VIEWZ, ctx.access(inViewZ), texture_usage::shader_read},
                {nrd::ResourceType::IN_NORMAL_ROUGHNESS, ctx.access(inNormalRoughness), texture_usage::shader_read},
                {nrd::ResourceType::IN_MV, ctx.access(inMotionVectors), texture_usage::shader_read},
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
