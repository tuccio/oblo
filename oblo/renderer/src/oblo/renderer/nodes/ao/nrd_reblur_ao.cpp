#include <oblo/renderer/nodes/ao/nrd_reblur_ao.hpp>

#include <oblo/renderer/graph/node_common.hpp>

#include <cstring>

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
            const vec2u resolution = ctx.access(inResolution);
            const camera_buffer& cam = ctx.access(inCamera);
            const f32 maxDistance = ctx.access(inMaxDistance);

            runner.resize(resolution);

            if (!hasPrevCamera)
            {
                prevView = cam.view;
                prevProjection = cam.projection;
            }

            nrd::CommonSettings common{};
            std::memcpy(common.viewToClipMatrix, &cam.projection, sizeof(mat4));
            std::memcpy(common.viewToClipMatrixPrev, &prevProjection, sizeof(mat4));
            std::memcpy(common.worldToViewMatrix, &cam.view, sizeof(mat4));
            std::memcpy(common.worldToViewMatrixPrev, &prevView, sizeof(mat4));

            common.resourceSize[0] = u16(resolution.x);
            common.resourceSize[1] = u16(resolution.y);
            common.resourceSizePrev[0] = u16(resolution.x);
            common.resourceSizePrev[1] = u16(resolution.y);
            common.rectSize[0] = u16(resolution.x);
            common.rectSize[1] = u16(resolution.y);
            common.rectSizePrev[0] = u16(resolution.x);
            common.rectSizePrev[1] = u16(resolution.y);

            common.denoisingRange = 10000.f;
            common.motionVectorScale[0] = -0.5f;
            common.motionVectorScale[1] = -0.5f;
            common.motionVectorScale[2] = 0.0f;
            common.frameIndex = ctx.get_current_frames_count();
            common.accumulationMode =
                hasPrevCamera ? nrd::AccumulationMode::CONTINUE : nrd::AccumulationMode::CLEAR_AND_RESTART;
            common.isMotionVectorInWorldSpace = false;

            runner.set_common_settings(common);

            nrd::ReblurSettings reblur{};
            reblur.hitDistanceParameters.A = maxDistance > 0.f ? maxDistance : 1.f;
            reblur.hitDistanceParameters.B = 0.f;
            reblur.hitDistanceParameters.C = 1.f;

            runner.set_denoiser_settings(kReblurAoId, &reblur);

            const nrd_resource_binding bindings[] = {
                {nrd::ResourceType::IN_DIFF_HITDIST, ctx.access(inHitDist), texture_usage::shader_read},
                {nrd::ResourceType::IN_VIEWZ, ctx.access(inViewZ), texture_usage::shader_read},
                {nrd::ResourceType::IN_NORMAL_ROUGHNESS, ctx.access(inNormalRoughness), texture_usage::shader_read},
                {nrd::ResourceType::IN_MV, ctx.access(inMotionVectors), texture_usage::shader_read},
                {nrd::ResourceType::OUT_DIFF_HITDIST, ctx.access(outAO), texture_usage::storage_write},
            };

            const nrd::Identifier ids[] = {kReblurAoId};
            runner.execute(ctx.get_command_buffer(), ids, bindings);

            prevView = cam.view;
            prevProjection = cam.projection;
            hasPrevCamera = true;

            ctx.end_pass();
        }
    }
}
