#include <oblo/renderer/nodes/shadows/nrd_sigma_shadow.hpp>

#include <oblo/renderer/data/light_data.hpp>
#include <oblo/renderer/graph/node_common.hpp>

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

            const nrd::CommonSettings common = make_nrd_common_settings(resolution,
                cam.view,
                cam.projection,
                prevView,
                prevProjection,
                ctx.get_current_frames_count(),
                !hasPrevCamera);

            runner.set_common_settings(common);

            const bool isDirectional = shadowCfg.type == gpu_light_type::directional;
            const vec3 lightDir = isDirectional ? shadowCfg.lightDirection : vec3{};

            const nrd::SigmaSettings sigma{
                .lightDirection = {lightDir.x, lightDir.y, lightDir.z},
                .planeDistanceSensitivity = cfg.planeDistanceSensitivity,
                .maxStabilizedFrameNum = shadowCfg.maxStabilizedFrameNum,
                .checkerboardMode = shadowCfg.halfRes ? nrd::CheckerboardMode::BLACK : nrd::CheckerboardMode::OFF,
            };

            runner.set_denoiser_settings(kSigmaShadowId, &sigma);

            const nrd_resource_binding bindings[] = {
                {nrd::ResourceType::IN_PENUMBRA, ctx.access(inPenumbra), texture_usage::shader_read},
                {nrd::ResourceType::IN_VIEWZ, ctx.access(inViewZ), texture_usage::shader_read},
                {nrd::ResourceType::IN_NORMAL_ROUGHNESS, ctx.access(inNormalRoughness), texture_usage::shader_read},
                {nrd::ResourceType::IN_MV, ctx.access(inMotionVectors), texture_usage::shader_read},
                {nrd::ResourceType::OUT_SHADOW_TRANSLUCENCY, ctx.access(outShadow), texture_usage::storage_write},
            };

            const nrd::Identifier ids[] = {kSigmaShadowId};
            runner.execute(ctx.get_command_buffer(), ids, bindings, "NRD Sigma Shadow");

            prevView = cam.view;
            prevProjection = cam.projection;
            hasPrevCamera = true;

            ctx.end_pass();
        }
    }
}
