#include <oblo/renderer/nodes/shadows/nrd_sigma_shadow.hpp>

#include <oblo/core/utility.hpp>
#include <oblo/renderer/data/light_data.hpp>
#include <oblo/renderer/graph/node_common.hpp>

namespace oblo
{
    namespace
    {
        constexpr nrd::Identifier kSigmaShadowId = 0;

        vec2u get_shadow_resolution(vec2u fullRes, bool halfRes)
        {
            return halfRes ? vec2u{round_up_div(fullRes.x, 2u), round_up_div(fullRes.y, 2u)} : fullRes;
        }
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
        const auto pass = ctx.empty_pass();
        passInstance = pass.get();

        const raytraced_shadow_config& shadowCfg = ctx.access(inShadowConfig);
        const vec2u resolution = get_shadow_resolution(ctx.access(inResolution), shadowCfg.halfRes);

        pass.acquire(inPenumbra, texture_usage::shader_read);

        if (shadowCfg.halfRes)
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

        pass.create(outShadow,
            {
                .width = resolution.x,
                .height = resolution.y,
                .format = gpu::image_format::r8_unorm,
                .stableId = stable_id_gen{}.make_texture(0),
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
            const raytraced_shadow_config& shadowCfg = ctx.access(inShadowConfig);
            const vec2u resolution = get_shadow_resolution(ctx.access(inResolution), shadowCfg.halfRes);
            const camera_buffer& cam = ctx.access(inCamera);
            const nrd_sigma_shadow_config& cfg = ctx.access(inConfig);

            runner.resize(resolution);

            if (!hasPrevCamera)
            {
                prevView = cam.view;
                prevProjection = cam.projection;
            }

            const u32 frameIndex = ctx.get_current_frames_count();
            const vec2 jitter = make_nrd_half_res_jitter(frameIndex, shadowCfg.halfRes);
            const vec2 jitterPrev =
                hasPrevCamera ? make_nrd_half_res_jitter(frameIndex - 1u, shadowCfg.halfRes) : jitter;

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

            const bool isDirectional = shadowCfg.type == gpu_light_type::directional;
            const vec3 lightDir = isDirectional ? shadowCfg.lightDirection : vec3{};

            const nrd::SigmaSettings sigma{
                .lightDirection = {lightDir.x, lightDir.y, lightDir.z},
                .planeDistanceSensitivity = cfg.planeDistanceSensitivity,
                .maxStabilizedFrameNum = shadowCfg.maxStabilizedFrameNum,
                .checkerboardMode = nrd::CheckerboardMode::OFF,
            };

            runner.set_denoiser_settings(kSigmaShadowId, &sigma);

            const nrd_resource_binding bindings[] = {
                {nrd::ResourceType::IN_PENUMBRA, ctx.access(inPenumbra), texture_usage::shader_read},
                {nrd::ResourceType::IN_VIEWZ,
                    ctx.access(shadowCfg.halfRes ? inHalfViewZ : inViewZ),
                    texture_usage::shader_read},
                {nrd::ResourceType::IN_NORMAL_ROUGHNESS,
                    ctx.access(shadowCfg.halfRes ? inHalfNormalRoughness : inNormalRoughness),
                    texture_usage::shader_read},
                {nrd::ResourceType::IN_MV,
                    ctx.access(shadowCfg.halfRes ? inHalfMotionVectors : inMotionVectors),
                    texture_usage::shader_read},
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
