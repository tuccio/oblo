#include <oblo/renderer/nodes/shadows/nrd_sigma_shadow.hpp>

#include <oblo/renderer/graph/node_common.hpp>

#include <cstring>

namespace oblo
{
    namespace
    {
        constexpr nrd::Identifier kSigmaShadowId = 0;
    }

    void nrd_sigma_shadow::init(const frame_graph_init_context& ctx)
    {
        const nrd::DenoiserDesc denoisers[] = {
            {
                .identifier = kSigmaShadowId,
                .denoiser = nrd::Denoiser::SIGMA_SHADOW,
            },
        };

        runner.init(ctx.get_gpu(), denoisers);
    }

    void nrd_sigma_shadow::build(const frame_graph_build_context& ctx)
    {
        passInstance = ctx.empty_pass();

        const vec2u resolution = ctx.access(inResolution);

        ctx.acquire(inPenumbra, texture_usage::shader_read);
        ctx.acquire(inViewZ, texture_usage::shader_read);
        ctx.acquire(inNormalRoughness, texture_usage::shader_read);
        ctx.acquire(inMotionVectors, texture_usage::shader_read);

        ctx.create(outShadow,
            {
                .width = resolution.x,
                .height = resolution.y,
                .format = gpu::image_format::r8_unorm,
                .isStable = true,
            },
            texture_usage::storage_write);
    }

    void nrd_sigma_shadow::execute(const frame_graph_execute_context& ctx)
    {
        if (!runner.is_initialized())
        {
            return;
        }

        if (const auto pass = ctx.begin_pass(passInstance))
        {
            const vec2u resolution = ctx.access(inResolution);
            const camera_buffer& cam = ctx.access(inCamera);
            const raytraced_shadow_config& shadowCfg = ctx.access(inShadowConfig);
            const nrd_sigma_shadow_config& cfg = ctx.access(inConfig);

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

            nrd::SigmaSettings sigma{};
            sigma.lightDirection[0] = shadowCfg.lightDirection.x;
            sigma.lightDirection[1] = shadowCfg.lightDirection.y;
            sigma.lightDirection[2] = shadowCfg.lightDirection.z;
            sigma.planeDistanceSensitivity = cfg.planeDistanceSensitivity;
            sigma.maxStabilizedFrameNum = cfg.maxStabilizedFrameNum;

            runner.set_denoiser_settings(kSigmaShadowId, &sigma);

            const nrd_resource_binding bindings[] = {
                {nrd::ResourceType::IN_PENUMBRA, ctx.access(inPenumbra), texture_usage::shader_read},
                {nrd::ResourceType::IN_VIEWZ, ctx.access(inViewZ), texture_usage::shader_read},
                {nrd::ResourceType::IN_NORMAL_ROUGHNESS, ctx.access(inNormalRoughness), texture_usage::shader_read},
                {nrd::ResourceType::IN_MV, ctx.access(inMotionVectors), texture_usage::shader_read},
                {nrd::ResourceType::OUT_SHADOW_TRANSLUCENCY, ctx.access(outShadow), texture_usage::storage_write},
            };

            const nrd::Identifier ids[] = {kSigmaShadowId};
            runner.execute(ctx.get_command_buffer(), ids, bindings);

            prevView = cam.view;
            prevProjection = cam.projection;
            hasPrevCamera = true;

            ctx.end_pass();
        }
    }
}
