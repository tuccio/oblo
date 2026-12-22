#include <oblo/renderer/nodes/visibility/visibility_pass.hpp>

#include <oblo/core/array_size.hpp>
#include <oblo/core/span.hpp>
#include <oblo/math/vec2u.hpp>
#include <oblo/renderer/data/draw_buffer_data.hpp>
#include <oblo/renderer/data/picking_configuration.hpp>
#include <oblo/renderer/draw/render_pass_initializer.hpp>
#include <oblo/renderer/graph/node_common.hpp>
#include <oblo/renderer/nodes/drawing/frustum_culling.hpp>

namespace oblo
{
    struct picking_excluded_tag;

    void visibility_pass::init(const frame_graph_init_context& ctx)
    {
        renderPass = ctx.register_render_pass({
            .name = "Visibility Pass",
            .stages = make_span_initializer<render_pass_stage>({
                {
                    .stage = gpu::shader_stage::mesh,
                    .shaderSourcePath = "./vulkan/shaders/visibility/visibility_pass.mesh.slang",
                },
                {
                    .stage = gpu::shader_stage::fragment,
                    // Kept as GLSL due to Slang lacking PerPrimitiveEXT on fragment inputs (shader-slang/slang#7019)
                    .shaderSourcePath = "./vulkan/shaders/visibility/visibility_pass.frag",
                },
            }),
        });
    }

    void visibility_pass::build(const frame_graph_build_context& ctx)
    {
        constexpr auto visibilityBufferFormat = gpu::image_format::r32g32_uint;

        if (isPickingInstance)
        {
            auto& reg = ctx.access(inRenderWorld).entityRegistry;
            pickingExcludedTag = reg->get_type_registry().find_tag<picking_excluded_tag>();
        }

        passInstance = ctx.render_pass(renderPass,
            {
                .renderTargets =
                    {
                        .colorAttachmentFormats = make_span_initializer<gpu::image_format>({visibilityBufferFormat}),
                        .depthFormat = gpu::image_format::d24_unorm_s8_uint,
                        .blendStates = make_span_initializer<gpu::color_blend_attachment_state>({{.enable = false}}),
                    },
                .depthStencilState =
                    {
                        .depthTestEnable = true,
                        .depthWriteEnable = true,
                        .depthCompareOp = gpu::compare_op::greater, // We use reverse depth
                    },
                .rasterizationState =
                    {
                        .polygonMode = gpu::polygon_mode::fill,
                        .cullMode = {},
                        .lineWidth = 1.f,
                    },
            });

        const auto resolution = ctx.access(inResolution);

        ctx.create(outVisibilityBuffer,
            {
                .width = resolution.x,
                .height = resolution.y,
                .format = visibilityBufferFormat,
            },
            texture_usage::render_target_write);

        {
            // Handle the double buffering of frame buffers
            copyPassInstance = {};

            const u8 writeDepthIndex = outputIndex;
            const u8 readDepthIndex = 1 - outputIndex;

            const pin::texture depthBuffers[] = {
                depthBuffer0,
                depthBuffer1,
            };

            ctx.create(depthBuffers[writeDepthIndex],
                {
                    .width = resolution.x,
                    .height = resolution.y,
                    .format = gpu::image_format::d24_unorm_s8_uint,
                    .isStable = !isPickingInstance,
                },
                texture_usage::depth_stencil_write);

            ctx.reroute(depthBuffers[writeDepthIndex], outDepthBuffer);

            if (!isPickingInstance)
            {
                ctx.create(depthBuffers[readDepthIndex],
                    {
                        .width = resolution.x,
                        .height = resolution.y,
                        .format = gpu::image_format::d24_unorm_s8_uint,
                        .isStable = true,
                    },
                    texture_usage::depth_stencil_read);

                ctx.reroute(depthBuffers[readDepthIndex], outLastFrameDepthBuffer);
            }

            outputIndex = readDepthIndex;
        }

        for (const auto& drawData : ctx.access(inDrawData))
        {
            ctx.acquire(drawData.drawCallCountBuffer, buffer_usage::indirect);
            ctx.acquire(drawData.preCullingIdMap, buffer_usage::storage_read);
        }

        for (const auto& drawCallBuffer : ctx.access(inDrawCallBuffer))
        {
            ctx.acquire(drawCallBuffer, buffer_usage::indirect);
        }

        ctx.acquire(inCameraBuffer, buffer_usage::uniform);
        ctx.acquire(inMeshDatabase, buffer_usage::storage_read);
        ctx.acquire(inEntitySetBuffer, buffer_usage::storage_read);

        acquire_instance_tables(ctx, inInstanceTables, inInstanceBuffers, buffer_usage::storage_read);
    }

    void visibility_pass::execute(const frame_graph_execute_context& ctx)
    {
        binding_table perDrawBindingTable;
        binding_table passBindingTable;

        passBindingTable.bind_buffers({
            {"b_CameraBuffer"_hsv, inCameraBuffer},
            {"b_MeshTables"_hsv, inMeshDatabase},
            {"b_InstanceTables"_hsv, inInstanceTables},
            {"b_EcsEntitySet"_hsv, inEntitySetBuffer},
        });

        const span drawData = ctx.access(inDrawData);

        const gpu::graphics_attachment colorAttachments[] = {
            {
                .image = ctx.access(outVisibilityBuffer),
                .loadOp = gpu::attachment_load_op::clear,
                .storeOp = gpu::attachment_store_op::store,
            },
        };

        const gpu::graphics_attachment depthAttachment{
            .image = ctx.access(outDepthBuffer),
            .loadOp = gpu::attachment_load_op::clear,
            .storeOp = gpu::attachment_store_op::store,
        };

        const gpu::graphics_pass_descriptor cfg{
            .renderResolution = ctx.get_resolution(outVisibilityBuffer),
            .colorAttachments = colorAttachments,
            .depthAttachment = depthAttachment,
        };

        if (!ctx.begin_pass(passInstance, cfg))
        {
            return;
        }

        ctx.set_viewport(cfg.renderResolution.x, cfg.renderResolution.y);
        ctx.set_scissor(0, 0, cfg.renderResolution.x, cfg.renderResolution.y);

        const binding_table* bindingTables[] = {
            &perDrawBindingTable,
            &passBindingTable,
        };

        const auto drawCallBufferSpan = ctx.access(inDrawCallBuffer);

        for (usize drawCallIndex = 0; drawCallIndex < drawData.size(); ++drawCallIndex)
        {
            const draw_buffer_data& culledDraw = drawData[drawCallIndex];
            OBLO_ASSERT(culledDraw.sourceData.kind == batch_kind::draw);

            if (isPickingInstance && pickingExcludedTag &&
                culledDraw.sourceData.componentsAndTags.tags.contains(pickingExcludedTag))
            {
                continue;
            }

            perDrawBindingTable.clear();

            perDrawBindingTable.bind_buffers({
                {"b_PreCullingIdMap"_hsv, culledDraw.preCullingIdMap},
            });

            struct visibility_pass_push_constants
            {
                u32 instanceTableId;
            };

            const visibility_pass_push_constants pushConstants{
                .instanceTableId = culledDraw.sourceData.instanceTableId,
            };

            ctx.bind_descriptor_sets(bindingTables);
            ctx.push_constants(gpu::shader_stage::mesh, 0, as_bytes(span{&pushConstants, 1}));

            ctx.draw_mesh_tasks_indirect_count(drawCallBufferSpan[drawCallIndex],
                0,
                culledDraw.drawCallCountBuffer,
                0,
                culledDraw.sourceData.numInstances);
        }

        ctx.end_pass();
    }
}