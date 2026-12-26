#include <oblo/renderer/nodes/shadows/raytraced_shadows.hpp>

#include <oblo/core/random_generator.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/core/unreachable.hpp>
#include <oblo/core/utility.hpp>
#include <oblo/math/vec2u.hpp>
#include <oblo/renderer/data/draw_buffer_data.hpp>
#include <oblo/renderer/data/picking_configuration.hpp>
#include <oblo/renderer/draw/binding_table.hpp>
#include <oblo/renderer/draw/compute_pass_initializer.hpp>
#include <oblo/renderer/graph/node_common.hpp>

namespace oblo
{
    void raytraced_shadows::init(const frame_graph_init_context& ctx)
    {
        shadowPass = ctx.register_compute_pass({
            .name = "Ray-Traced Shadows",
            .shaderSourcePath = "./vulkan/shaders/shadows/rtshadows.slang",
        });
    }

    void raytraced_shadows::build(const frame_graph_build_context& ctx)
    {
        const auto& cfg = ctx.access(inConfig);

        string_builder shadowType;
        shadowType.format("SHADOW_TYPE {}", u32(cfg.type));

        string_builder shadowHard;
        shadowHard.format("SHADOW_HARD {}", u32{cfg.hardShadows});

        string_builder halfRes;
        halfRes.format("HALF_RES {}", u32{cfg.halfRes});

        const hashed_string_view defines[] = {
            shadowType.as<hashed_string_view>(),
            shadowHard.as<hashed_string_view>(),
            halfRes.as<hashed_string_view>(),
        };

        const auto pass = ctx.compute_pass(shadowPass, {.defines = defines});
        shadowPassInstance = pass.get();

        const auto resolution = ctx.access(inResolution);
        const vec2u outRes =
            cfg.halfRes ? vec2u{round_up_div(resolution.x, 2u), round_up_div(resolution.y, 2u)} : resolution;

        pass.create(outShadow,
            {
                .width = outRes.x,
                .height = outRes.y,
                .format = gpu::image_format::r8_unorm,
            },
            texture_usage::storage_write);

        pass.create(outPenumbra,
            {
                .width = outRes.x,
                .height = outRes.y,
                .format = gpu::image_format::r16_sfloat,
            },
            texture_usage::storage_write);

        pass.acquire(inDepthBuffer, texture_usage::shader_read);
        pass.acquire(cfg.halfRes ? inHalfNormalRoughness : inNormalRoughness, texture_usage::shader_read);

        pass.acquire(inCameraBuffer, buffer_usage::uniform);
        pass.acquire(inLightBuffer, buffer_usage::storage_read);
        pass.acquire(inMeshDatabase, buffer_usage::storage_read);
        acquire_instance_tables(ctx, pass, inInstanceTables, inInstanceBuffers, buffer_usage::storage_read);

        randomSeed = ctx.get_random_generator().generate();
    }

    void raytraced_shadows::execute(const frame_graph_execute_context& ctx)
    {
        const auto& cfg = ctx.access(inConfig);

        binding_table bindingTable;

        bindingTable.bind_buffers({
            {"b_CameraBuffer", inCameraBuffer},
            {"b_LightData", inLightBuffer},
            {"b_MeshTables", inMeshDatabase},
            {"b_InstanceTables", inInstanceTables},
        });

        bindingTable.bind_textures({
            {"t_InDepthBuffer", inDepthBuffer},
            {"t_InNormalRoughness", cfg.halfRes ? inHalfNormalRoughness : inNormalRoughness},
            {"t_OutShadow", outShadow},
            {"t_OutPenumbra", outPenumbra},
        });

        bindingTable.bind("u_SceneTLAS", inSceneTlas);

        if (const auto pass = ctx.begin_pass(shadowPassInstance))
        {
            const auto resolution = ctx.access(inResolution);

            struct push_constants
            {
                u32 randomSeed;
                u32 lightIndex;
                f32 punctualLightRadius;
                f32 maxDistance;
                u32 frameIndex;
            };

            const push_constants constants{
                .randomSeed = randomSeed,
                .lightIndex = cfg.lightIndex,
                .punctualLightRadius = cfg.shadowPunctualRadius,
                .maxDistance = cfg.maxDistance,
                .frameIndex = ctx.get_current_frames_count(),
            };

            ctx.bind_descriptor_sets(bindingTable);

            ctx.push_constants(gpu::shader_stage::compute, 0, as_bytes(span{&constants, 1}));

            const vec2u dispatchRes =
                cfg.halfRes ? vec2u{round_up_div(resolution.x, 2u), round_up_div(resolution.y, 2u)} : resolution;

            ctx.dispatch_compute(round_up_div(dispatchRes.x, 8u), round_up_div(dispatchRes.y, 8u), 1);

            ctx.end_pass();
        }
    }
}
