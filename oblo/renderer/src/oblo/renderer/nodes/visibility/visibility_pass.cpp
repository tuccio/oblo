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
    struct alpha_masked_tag;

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

        {
            auto& renderWorld = ctx.access(inRenderWorld);
            ecs::entity_registry* const reg = renderWorld.entityRegistry;
            OBLO_ASSERT(reg);

            const ecs::type_registry& types = reg->get_type_registry();

            alphaMaskedTag = types.find_tag<alpha_masked_tag>();
            pickingExcludedTag = isPickingInstance ? types.find_tag<picking_excluded_tag>() : ecs::tag_type{};
        }

        const span drawDataSpan = ctx.access(inDrawData);
        const span drawCallBufferSpan = ctx.access(inDrawCallBuffer);

        hasAlphaMaskedDraws = false;

        if (alphaMaskedTag)
        {
            for (usize drawCallIndex = 0; drawCallIndex < drawDataSpan.size(); ++drawCallIndex)
            {
                const draw_buffer_data& culledDraw = drawDataSpan[drawCallIndex];

                if (isPickingInstance && pickingExcludedTag &&
                    culledDraw.sourceData.componentsAndTags.tags.contains(pickingExcludedTag))
                {
                    continue;
                }

                if (culledDraw.sourceData.componentsAndTags.tags.contains(alphaMaskedTag))
                {
                    hasAlphaMaskedDraws = true;
                    break;
                }
            }
        }

        const auto createPipeline = [&](span<const hashed_string_view> defines)
        {
            return ctx.render_pass(renderPass,
                {
                    .renderTargets =
                        {
                            .colorAttachmentFormats =
                                make_span_initializer<gpu::image_format>({visibilityBufferFormat}),
                            .depthFormat = gpu::image_format::d24_unorm_s8_uint,
                            .blendStates =
                                make_span_initializer<gpu::color_blend_attachment_state>({{.enable = false}}),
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
                    .defines = defines,
                });
        };

        const auto acquireSharedBuffers = [&]
        {
            ctx.acquire(inCameraBuffer, buffer_usage::uniform);
            ctx.acquire(inMeshDatabase, buffer_usage::storage_read);
            ctx.acquire(inEntitySetBuffer, buffer_usage::storage_read);

            acquire_instance_tables(ctx, inInstanceTables, inInstanceBuffers, buffer_usage::storage_read);
        };

        const auto acquireDrawBuffers = [&](bool alphaMasked)
        {
            for (usize drawCallIndex = 0; drawCallIndex < drawDataSpan.size(); ++drawCallIndex)
            {
                const draw_buffer_data& culledDraw = drawDataSpan[drawCallIndex];
                const bool batchIsAlphaMasked =
                    alphaMaskedTag && culledDraw.sourceData.componentsAndTags.tags.contains(alphaMaskedTag);

                if (batchIsAlphaMasked != alphaMasked)
                {
                    continue;
                }

                ctx.acquire(culledDraw.drawCallCountBuffer, buffer_usage::indirect);
                ctx.acquire(culledDraw.preCullingIdMap, buffer_usage::storage_read);
                ctx.acquire(drawCallBufferSpan[drawCallIndex], buffer_usage::indirect);
            }
        };

        passInstance = createPipeline({});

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

        acquireDrawBuffers(false);
        acquireSharedBuffers();

        alphaMaskedPassInstance = {};

        if (hasAlphaMaskedDraws)
        {
            alphaMaskedPassInstance =
                createPipeline(make_span_initializer<hashed_string_view>({"OBLO_ALPHA_MASK"_hsv}));

            ctx.acquire(outVisibilityBuffer, texture_usage::render_target_write);
            ctx.acquire(outDepthBuffer, texture_usage::depth_stencil_write);

            acquireDrawBuffers(true);
            acquireSharedBuffers();
        }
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

        const span drawCallBufferSpan = ctx.access(inDrawCallBuffer);
        const span drawDataSpan = ctx.access(inDrawData);

        const auto drawBatches = [&](bool alphaMasked)
        {
            for (usize drawCallIndex = 0; drawCallIndex < drawDataSpan.size(); ++drawCallIndex)
            {
                const draw_buffer_data& culledDraw = drawDataSpan[drawCallIndex];
                OBLO_ASSERT(culledDraw.sourceData.kind == batch_kind::draw);

                if (isPickingInstance && pickingExcludedTag &&
                    culledDraw.sourceData.componentsAndTags.tags.contains(pickingExcludedTag))
                {
                    continue;
                }

                const bool batchIsAlphaMasked =
                    alphaMaskedTag && culledDraw.sourceData.componentsAndTags.tags.contains(alphaMaskedTag);

                if (batchIsAlphaMasked != alphaMasked)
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
        };

        drawBatches(false);
        ctx.end_pass();

        if (hasAlphaMaskedDraws)
        {
            const gpu::graphics_attachment loadColorAttachments[] = {
                {
                    .image = ctx.access(outVisibilityBuffer),
                    .loadOp = gpu::attachment_load_op::load,
                    .storeOp = gpu::attachment_store_op::store,
                },
            };

            const gpu::graphics_attachment loadDepthAttachment{
                .image = ctx.access(outDepthBuffer),
                .loadOp = gpu::attachment_load_op::load,
                .storeOp = gpu::attachment_store_op::store,
            };

            const gpu::graphics_pass_descriptor loadCfg{
                .renderResolution = ctx.get_resolution(outVisibilityBuffer),
                .colorAttachments = loadColorAttachments,
                .depthAttachment = loadDepthAttachment,
            };

            const bool began = bool(ctx.begin_pass(alphaMaskedPassInstance, loadCfg));

            if (isPickingInstance)
            {
                u32 alphaMaskedBatchCount{};

                for (const auto& culledDraw : drawDataSpan)
                {
                    if (alphaMaskedTag && culledDraw.sourceData.componentsAndTags.tags.contains(alphaMaskedTag) &&
                        !(pickingExcludedTag &&
                            culledDraw.sourceData.componentsAndTags.tags.contains(pickingExcludedTag)))
                    {
                        ++alphaMaskedBatchCount;
                    }
                }
            }

            if (began)
            {
                ctx.set_viewport(loadCfg.renderResolution.x, loadCfg.renderResolution.y);
                ctx.set_scissor(0, 0, loadCfg.renderResolution.x, loadCfg.renderResolution.y);
                drawBatches(true);
                ctx.end_pass();
            }
        }
        else if (isPickingInstance)
        {
            log::info("Picking skipped alphaMaskedPassInstance: hasAlphaMaskedDraws=false alphaMaskedTagValid={} "
                      "totalDraws={}",
                bool(alphaMaskedTag),
                drawDataSpan.size());
        }
    }
}