#include <oblo/renderer/nodes/visibility/visibility_extra_buffers.hpp>

#include <oblo/core/allocation_helpers.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/math/vec2u.hpp>
#include <oblo/renderer/draw/binding_table.hpp>
#include <oblo/renderer/draw/compute_pass_initializer.hpp>
#include <oblo/renderer/graph/node_common.hpp>

namespace oblo
{
    void visibility_extra_buffers::init(const frame_graph_init_context& ctx)
    {
        extraBuffersPassMV = ctx.register_compute_pass({
            .name = "Visibility Temporal Pass (Motion Vectors)",
            .shaderSourcePath = "./vulkan/shaders/visibility/visibility_extra_buffers.slang",
            .entryPoint = "main_motion_vectors",
        });

        extraBuffersPassDisocc = ctx.register_compute_pass({
            .name = "Visibility Temporal Pass (Disocclusion)",
            .shaderSourcePath = "./vulkan/shaders/visibility/visibility_extra_buffers.slang",
            .entryPoint = "main_disocclusion",
        });

        extraBuffersPassBoth = ctx.register_compute_pass({
            .name = "Visibility Temporal Pass (MV + Disocclusion)",
            .shaderSourcePath = "./vulkan/shaders/visibility/visibility_extra_buffers.slang",
            .entryPoint = "main_both",
        });
    }

    void visibility_extra_buffers::build(const frame_graph_build_context& ctx)
    {
        enabledBuffers = {};
        extraBuffersPassInstance = {};

        enabledBuffers.assign(enabled_buffers::motion_vectors, ctx.is_active_output(outMotionVectors));
        enabledBuffers.assign(enabled_buffers::disocclusion_mask, ctx.is_active_output(outDisocclusionMask));

        if (enabledBuffers.is_empty())
        {
            return;
        }

        const bool outMV = enabledBuffers.contains(enabled_buffers::motion_vectors);
        const bool outDisocc = enabledBuffers.contains(enabled_buffers::disocclusion_mask);
        const h32<compute_pass> pass =
            (outMV && outDisocc) ? extraBuffersPassBoth : (outMV ? extraBuffersPassMV : extraBuffersPassDisocc);

        const auto passBuilder = ctx.compute_pass(pass, {});
        extraBuffersPassInstance = passBuilder.get();

        const auto imageInitializer = ctx.get_current_initializer(inVisibilityBuffer);
        imageInitializer.assert_value();

        if (enabledBuffers.contains(enabled_buffers::motion_vectors))
        {
            passBuilder.create(outMotionVectors,
                {
                    .width = imageInitializer->width,
                    .height = imageInitializer->height,
                    .format = gpu::image_format::r16g16_sfloat,
                },
                texture_usage::storage_write);
        }

        if (enabledBuffers.contains(enabled_buffers::disocclusion_mask))
        {
            passBuilder.create(outDisocclusionMask,
                {
                    .width = imageInitializer->width,
                    .height = imageInitializer->height,
                    .format = gpu::image_format::r8_unorm,
                },
                texture_usage::storage_write);
        }

        passBuilder.acquire(inCameraBuffer, buffer_usage::uniform);
        passBuilder.acquire(inVisibilityBuffer, texture_usage::storage_read);

        passBuilder.acquire(inMeshDatabase, buffer_usage::storage_read);

        acquire_instance_tables(ctx, passBuilder, inInstanceTables, inInstanceBuffers, buffer_usage::storage_read);

        if (enabledBuffers.contains_all(enabled_buffers::disocclusion_mask | enabled_buffers::motion_vectors))
        {
            passBuilder.acquire(inLastFrameDepth, texture_usage::shader_read);
            passBuilder.acquire(inCurrentDepth, texture_usage::shader_read);
        }
    }

    void visibility_extra_buffers::execute(const frame_graph_execute_context& ctx)
    {
        OBLO_ASSERT(!enabledBuffers.is_empty());

        if (enabledBuffers.is_empty()) [[unlikely]]
        {
            return;
        }

        if (const auto pass = ctx.begin_pass(extraBuffersPassInstance))
        {
            const vec2u resolution = ctx.get_resolution(inVisibilityBuffer);

            binding_table bindingTable;

            bindingTable.bind_buffers({
                {"b_InstanceTables"_hsv, inInstanceTables},
                {"b_MeshTables"_hsv, inMeshDatabase},
                {"b_CameraBuffer"_hsv, inCameraBuffer},
            });

            bindingTable.bind_textures({
                {"t_InVisibilityBuffer"_hsv, inVisibilityBuffer},
            });

            if (enabledBuffers.contains(enabled_buffers::disocclusion_mask))
            {
                bindingTable.bind_textures({
                    {"t_OutDisocclusionMask"_hsv, outDisocclusionMask},
                });
            }

            if (enabledBuffers.contains(enabled_buffers::motion_vectors))
            {
                bindingTable.bind_textures({
                    {"t_OutMotionVectors"_hsv, outMotionVectors},
                });
            }

            if (enabledBuffers.contains_any(enabled_buffers::disocclusion_mask | enabled_buffers::motion_vectors))
            {
                bindingTable.bind_textures({
                    {"t_InCurrentDepth"_hsv, inCurrentDepth},
                    {"t_InLastFrameDepth"_hsv, inLastFrameDepth},
                });
            }

            ctx.bind_descriptor_sets(bindingTable);

            ctx.dispatch_compute(round_up_div(resolution.x, 8u), round_up_div(resolution.y, 8u), 1);

            ctx.end_pass();
        }
    }
}
