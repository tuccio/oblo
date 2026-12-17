#include <oblo/ui/renderer/ui_layout_render_node.hpp>

#include <oblo/core/allocation_helpers.hpp>
#include <oblo/core/span.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/core/utility.hpp>
#include <oblo/math/vec2.hpp>
#include <oblo/math/vec4.hpp>
#include <oblo/renderer/draw/binding_table.hpp>
#include <oblo/renderer/draw/compute_pass_initializer.hpp>
#include <oblo/renderer/draw/render_pass_initializer.hpp>
#include <oblo/renderer/graph/frame_graph_context.hpp>
#include <oblo/renderer/graph/node_common.hpp>

namespace oblo
{
    void ui_external_image_push_node::build(const frame_graph_build_context& ctx)
    {
        if (ctx.has_source(inTexture))
        {
            ctx.push(outImageSink, {inTexture, ctx.access(inSlot)});
        }
    }

    void ui_layout_render_node::init(const frame_graph_init_context& ctx)
    {
        rasterizePass = ctx.register_render_pass({
            .name = "UI Layout Rasterize",
            .stages = make_span_initializer<render_pass_stage>({
                {
                    .stage = gpu::shader_stage::vertex,
                    .shaderSourcePath = "./ui_layout/shaders/ui_layout_rasterize.vert",
                },
                {
                    .stage = gpu::shader_stage::fragment,
                    .shaderSourcePath = "./ui_layout/shaders/ui_layout_rasterize.frag",
                },
            }),
        });
    }

    void ui_layout_render_node::build(const frame_graph_build_context& ctx)
    {
        const span<const ui::draw_command> drawCommands = ctx.access(inDrawCommands);

        auto* const atlasCache = ctx.access(inAtlasCache);
        OBLO_ASSERT(atlasCache);

        const auto resolution = ctx.access(inResolution);
        const u32 width = max(resolution.x, 1u);
        const u32 height = max(resolution.y, 1u);

        const span<const ui::texture> textures = ctx.access(inTextures);
        const span<const ui::texture_command> textureCommands = ctx.access(inTextureCommands);

        // Apply the per-frame atlas changes (creates/updates/destroys) and keep the
        // resident GPU textures in sync with the CPU-side atlases.
        atlasCache->sync(ctx, textures, textureCommands);

        rasterizePassInstance =
            ctx
                .render_pass(rasterizePass,
                    {
                        .renderTargets =
                            {
                                .colorAttachmentFormats = make_span_initializer({gpu::image_format::r8g8b8a8_srgb}),
                                .blendStates = make_span_initializer({
                                    gpu::color_blend_attachment_state{
                                        .enable = true,
                                        .srcColorBlendFactor = gpu::blend_factor::src_alpha,
                                        .dstColorBlendFactor = gpu::blend_factor::one_minus_src_alpha,
                                        .colorBlendOp = gpu::blend_op::add,
                                        .srcAlphaBlendFactor = gpu::blend_factor::one,
                                        .dstAlphaBlendFactor = gpu::blend_factor::one_minus_src_alpha,
                                        .alphaBlendOp = gpu::blend_op::add,
                                        .colorWriteMask = gpu::color_component::r | gpu::color_component::g |
                                            gpu::color_component::b | gpu::color_component::a,
                                    },
                                }),
                            },
                        .depthStencilState =
                            {
                                .depthTestEnable = false,
                                .depthWriteEnable = false,
                            },
                        .rasterizationState =
                            {
                                .polygonMode = gpu::polygon_mode::fill,
                                .cullMode = {},
                                .lineWidth = 1.f,
                            },
                        .primitiveTopology = gpu::primitive_topology::triangle_fan,
                    });

        // Acquire any external frame-graph textures (e.g. 3D viewports) pushed this frame.
        externalTextures.clear();
        for (const auto& ext : ctx.access(inExternalImages))
        {
            if (ext.slot >= externalTextures.size())
            {
                externalTextures.resize(ext.slot + 1);
            }
            externalTextures[ext.slot] = ctx.acquire_bindless(ext.texture, texture_usage::shader_read);
        }

        // Build the per-draw instance data and scissor batches.
        instances.clear();
        instances.reserve(drawCommands.size());
        batches.clear();

        constexpr u32 flag_rgba = 1u;
        constexpr u32 flag_line = 2u;
        constexpr u32 flag_triangle = 4u;
        constexpr u32 flag_gradient_h = 8u;
        constexpr u32 flag_gradient_v = 16u;

        i32 curScissorX = 0;
        i32 curScissorY = 0;
        u32 curScissorW = width;
        u32 curScissorH = height;

        auto ensureBatch = [&]()
        {
            if (batches.empty() || batches.back().scissorX != curScissorX || batches.back().scissorY != curScissorY ||
                batches.back().scissorW != curScissorW || batches.back().scissorH != curScissorH)
            {
                if (!batches.empty() && batches.back().instanceCount == 0)
                {
                    batches.back() = {instances.size32(), 0u, curScissorX, curScissorY, curScissorW, curScissorH};
                }
                else
                {
                    batches.push_back({instances.size32(), 0u, curScissorX, curScissorY, curScissorW, curScissorH});
                }
            }
        };

        auto intersectsScissor = [&](const ui::rect& r) -> bool
        {
            const f32 sx0 = f32(curScissorX);
            const f32 sy0 = f32(curScissorY);
            const f32 sx1 = sx0 + f32(curScissorW);
            const f32 sy1 = sy0 + f32(curScissorH);
            return r.x < sx1 && (r.x + r.width) > sx0 && r.y < sy1 && (r.y + r.height) > sy0;
        };

        auto pushInstance = [&](const ui_instance& inst)
        {
            ensureBatch();
            instances.push_back(inst);
            ++batches.back().instanceCount;
        };

        for (const auto& cmd : drawCommands)
        {
            switch (cmd.kind)
            {
            case ui::draw_command_kind::clip:
                if (cmd.clip.enabled)
                {
                    const i32 x0 = max(0, i32(cmd.clip.bounds.x));
                    const i32 y0 = max(0, i32(cmd.clip.bounds.y));
                    const i32 x1 = min(i32(width), i32(cmd.clip.bounds.x + cmd.clip.bounds.width + 0.5f));
                    const i32 y1 = min(i32(height), i32(cmd.clip.bounds.y + cmd.clip.bounds.height + 0.5f));
                    curScissorX = x0;
                    curScissorY = y0;
                    curScissorW = u32(max(0, x1 - x0));
                    curScissorH = u32(max(0, y1 - y0));
                }
                else
                {
                    curScissorX = 0;
                    curScissorY = 0;
                    curScissorW = width;
                    curScissorH = height;
                }
                break;

            case ui::draw_command_kind::rect:
            case ui::draw_command_kind::gradient_rect_h:
            case ui::draw_command_kind::gradient_rect_v: {
                if (!intersectsScissor(cmd.rect.bounds))
                {
                    break;
                }

                u32 rectFlags = 0u;
                if (cmd.kind == ui::draw_command_kind::gradient_rect_h)
                {
                    rectFlags = flag_gradient_h;
                }
                else if (cmd.kind == ui::draw_command_kind::gradient_rect_v)
                {
                    rectFlags = flag_gradient_v;
                }

                pushInstance({
                    .rect = vec4{cmd.rect.bounds.x, cmd.rect.bounds.y, cmd.rect.bounds.width, cmd.rect.bounds.height},
                    .color = vec4{cmd.fill.r, cmd.fill.g, cmd.fill.b, cmd.fill.a},
                    .borderColor = vec4{cmd.rect.borderColor.r,
                        cmd.rect.borderColor.g,
                        cmd.rect.borderColor.b,
                        cmd.rect.borderColor.a},
                    .cornerRadius = cmd.rect.cornerRadius,
                    .uvRect = {},
                    .textureId = 0u,
                    .borderWidth = cmd.rect.borderWidth,
                    .flags = rectFlags,
                });
                break;
            }

            case ui::draw_command_kind::textured_rect: {
                if (!intersectsScissor(cmd.texturedRect.bounds))
                {
                    break;
                }

                h32<resident_texture> textureId{};
                u32 flags = 0u;

                if ((cmd.texturedRect.texture.value & ui_external_texture_bit) != 0u)
                {
                    const u32 slot = cmd.texturedRect.texture.value & ~ui_external_texture_bit;
                    if (slot < externalTextures.size())
                    {
                        textureId = externalTextures[slot];
                    }
                    flags = flag_rgba;
                }
                else if (cmd.texturedRect.texture)
                {
                    textureId = atlasCache->get_resident(ctx, cmd.texturedRect.texture);
                    for (const auto& t : textures)
                    {
                        if (t.id == cmd.texturedRect.texture &&
                            (t.format == ui::texture_format::rgba8_unorm || t.format == ui::texture_format::rgba8_srgb))
                        {
                            flags = flag_rgba;
                            break;
                        }
                    }
                }

                if (!textureId)
                {
                    break;
                }

                pushInstance({
                    .rect = vec4{cmd.texturedRect.bounds.x,
                        cmd.texturedRect.bounds.y,
                        cmd.texturedRect.bounds.width,
                        cmd.texturedRect.bounds.height},
                    .color = vec4{cmd.fill.r, cmd.fill.g, cmd.fill.b, cmd.fill.a},
                    .borderColor = {},
                    .cornerRadius = {},
                    .uvRect = cmd.texturedRect.uvRect,
                    .textureId = textureId.value,
                    .borderWidth = 0.f,
                    .flags = flags,
                });
                break;
            }

            case ui::draw_command_kind::line:
                pushInstance({
                    .rect = vec4{cmd.line.p0.x, cmd.line.p0.y, cmd.line.p1.x, cmd.line.p1.y},
                    .color = vec4{cmd.fill.r, cmd.fill.g, cmd.fill.b, cmd.fill.a},
                    .borderColor = {},
                    .cornerRadius = {},
                    .uvRect = {},
                    .textureId = 0u,
                    .borderWidth = cmd.line.thickness,
                    .flags = flag_line,
                });
                break;

            case ui::draw_command_kind::cubic_bezier: {
                constexpr u32 segments = 24;
                vec2 prev = cmd.cubicBezier.p0;
                for (u32 i = 1; i <= segments; ++i)
                {
                    const f32 t = f32(i) / f32(segments);
                    const f32 u = 1.f - t;
                    const vec2 pt = cmd.cubicBezier.p0 * (u * u * u) + cmd.cubicBezier.p1 * (3.f * u * u * t) +
                        cmd.cubicBezier.p2 * (3.f * u * t * t) + cmd.cubicBezier.p3 * (t * t * t);

                    pushInstance({
                        .rect = vec4{prev.x, prev.y, pt.x, pt.y},
                        .color = vec4{cmd.fill.r, cmd.fill.g, cmd.fill.b, cmd.fill.a},
                        .borderColor = {},
                        .cornerRadius = {},
                        .uvRect = {},
                        .textureId = 0u,
                        .borderWidth = cmd.cubicBezier.thickness,
                        .flags = flag_line,
                    });
                    prev = pt;
                }
                break;
            }

            case ui::draw_command_kind::triangle:
                pushInstance({
                    .rect = vec4{cmd.triangle.p0.x, cmd.triangle.p0.y, cmd.triangle.p1.x, cmd.triangle.p1.y},
                    .color = vec4{cmd.fill.r, cmd.fill.g, cmd.fill.b, cmd.fill.a},
                    .borderColor = {},
                    .cornerRadius = {},
                    .uvRect = vec4{cmd.triangle.p2.x, cmd.triangle.p2.y, 0.f, 0.f},
                    .textureId = 0u,
                    .borderWidth = 0.f,
                    .flags = flag_triangle,
                });
                break;
            }
        }

        instanceCount = instances.size32();

        if (instanceCount > 0)
        {
            const auto staged = ctx.stage_upload(as_bytes(span<const ui_instance>{instances.data(), instances.size()}));
            ctx.create(instanceBuffer, staged, buffer_usage::storage_read);
        }

        ctx.create(outImage,
            texture_resource_initializer{
                .width = width,
                .height = height,
                .format = gpu::image_format::r8g8b8a8_srgb,
            },
            texture_usage::render_target_write);
    }

    void ui_layout_render_node::execute(const frame_graph_execute_context& ctx)
    {
        if (!rasterizePassInstance)
        {
            return;
        }

        auto* const atlasCache = ctx.access(inAtlasCache);

        // Upload any atlas pixels that changed this frame before rasterizing.
        if (atlasCache)
        {
            atlasCache->execute(ctx);
        }

        const auto rawResolution = ctx.access(inResolution);
        const vec2u resolution{max(rawResolution.x, 1u), max(rawResolution.y, 1u)};

        if (ctx.begin_pass(rasterizePassInstance,
                {
                    .renderResolution = resolution,
                    .colorAttachments = make_span_initializer<gpu::graphics_attachment>({{
                        .image = ctx.access(outImage),
                        .loadOp = gpu::attachment_load_op::clear,
                        .storeOp = gpu::attachment_store_op::store,
                    }}),
                }))
        {
            if (instanceCount > 0)
            {
                binding_table bindingTable;

                bindingTable.bind_buffers({
                    {"b_ElementsData"_hsv, instanceBuffer},
                });

                ctx.bind_descriptor_sets(bindingTable);

                struct push_constants
                {
                    vec2u resolution;
                };

                const push_constants pushConstants{
                    .resolution = resolution,
                };

                ctx.push_constants(gpu::shader_stage::vertex, 0, as_bytes(span{&pushConstants, 1}));

                ctx.set_viewport(resolution.x, resolution.y);

                for (const auto& batch : batches)
                {
                    if (batch.instanceCount == 0 || batch.scissorW == 0 || batch.scissorH == 0)
                    {
                        continue;
                    }

                    ctx.set_scissor(batch.scissorX, batch.scissorY, batch.scissorW, batch.scissorH);
                    ctx.draw(4u, batch.instanceCount, 0u, batch.firstInstance);
                }
            }

            ctx.end_pass();
        }
    }
}
