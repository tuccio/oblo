#include <oblo/renderer/nodes/ao/nrd_reblur_ao.hpp>

#include <oblo/core/utility.hpp>
#include <oblo/renderer/draw/binding_table.hpp>
#include <oblo/renderer/draw/compute_pass_initializer.hpp>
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

    void nrd_reblur_ao_downsample::init(const frame_graph_init_context& ctx)
    {
        downsamplePass = ctx.register_compute_pass({
            .name = "NRD AO MV Downsample",
            .shaderSourcePath = "./vulkan/shaders/ao/rtao_nrd_downsample.slang",
        });
    }

    void nrd_reblur_ao_downsample::build(const frame_graph_build_context& ctx)
    {
        const bool halfRes = ctx.access(inHalfRes);

        if (!halfRes)
        {
            downsamplePassInstance = {};
            ctx.reroute(inMotionVectors, outMotionVectors);
            return;
        }

        downsamplePassInstance = ctx.compute_pass(downsamplePass, {});

        const vec2u halfResSize = get_ao_resolution(ctx.access(inResolution), true);

        ctx.acquire(inMotionVectors, texture_usage::shader_read);

        ctx.create(outMotionVectors,
            {
                .width = halfResSize.x,
                .height = halfResSize.y,
                .format = gpu::image_format::r16g16_sfloat,
            },
            texture_usage::storage_write);
    }

    void nrd_reblur_ao_downsample::execute(const frame_graph_execute_context& ctx)
    {
        if (!downsamplePassInstance)
        {
            return;
        }

        if (const auto pass = ctx.begin_pass(downsamplePassInstance))
        {
            const vec2u halfResSize = get_ao_resolution(ctx.access(inResolution), true);

            binding_table bindingTable;
            bindingTable.bind_textures({
                {"t_InMotionVectors"_hsv, inMotionVectors},
                {"t_OutMotionVectors"_hsv, outMotionVectors},
            });

            const u32 frameIndex = ctx.get_current_frames_count();

            ctx.bind_descriptor_sets(bindingTable);
            ctx.push_constants(gpu::shader_stage::compute, 0, as_bytes(span{&frameIndex, 1}));
            ctx.dispatch_compute(round_up_div(halfResSize.x, 8u), round_up_div(halfResSize.y, 8u), 1);

            ctx.end_pass();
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
        passInstance = ctx.empty_pass();

        const vec2u resolution = get_ao_resolution(ctx.access(inResolution), ctx.access(inHalfRes));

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
            const vec2u resolution = get_ao_resolution(ctx.access(inResolution), ctx.access(inHalfRes));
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
            runner.execute(ctx.get_command_buffer(), ids, bindings);

            prevView = cam.view;
            prevProjection = cam.projection;
            hasPrevCamera = true;

            ctx.end_pass();
        }
    }
}
