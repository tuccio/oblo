#include <oblo/renderer/nodes/particles/particle_render.hpp>

#include <oblo/math/vec2u.hpp>
#include <oblo/renderer/draw/binding_table.hpp>
#include <oblo/renderer/draw/render_pass_initializer.hpp>
#include <oblo/renderer/graph/node_common.hpp>

namespace oblo
{
    void particle_render::init(const frame_graph_init_context& ctx)
    {
        renderPass = ctx.register_render_pass({
            .name = "Particle Render",
            .stages = make_span_initializer<render_pass_stage>({
                {
                    .stage = gpu::shader_stage::vertex,
                    .shaderSourcePath = "",
                },
                {
                    .stage = gpu::shader_stage::fragment,
                    .shaderSourcePath = "",
                },
            }),
        });
    }

    void particle_render::build(const frame_graph_build_context& ctx)
    {
        const span emitters = ctx.access(inEmitters);
        passInstances.clear();
        passInstances.resize(emitters.size());

        const auto colorInit = ctx.get_current_initializer(inOutShadedImage);

        if (!emitters.empty() && colorInit)
        {
            for (usize i = 0; i < emitters.size(); ++i)
            {
                const auto& e = emitters[i];

                if (e.vertexBytecode.data.empty() || e.fragmentBytecode.data.empty())
                {
                    continue;
                }

                const gpu::color_blend_attachment_state blendState = e.additive
                    ? gpu::color_blend_attachment_state{
                          .enable = true,
                          .srcColorBlendFactor = gpu::blend_factor::src_alpha,
                          .dstColorBlendFactor = gpu::blend_factor::one,
                          .colorBlendOp = gpu::blend_op::add,
                          .srcAlphaBlendFactor = gpu::blend_factor::one,
                          .dstAlphaBlendFactor = gpu::blend_factor::one,
                          .alphaBlendOp = gpu::blend_op::add,
                      }
                    : gpu::color_blend_attachment_state{
                          .enable = true,
                          .srcColorBlendFactor = gpu::blend_factor::src_alpha,
                          .dstColorBlendFactor = gpu::blend_factor::one_minus_src_alpha,
                          .colorBlendOp = gpu::blend_op::add,
                          .srcAlphaBlendFactor = gpu::blend_factor::one,
                          .dstAlphaBlendFactor = gpu::blend_factor::one_minus_src_alpha,
                          .alphaBlendOp = gpu::blend_op::add,
                      };

                const shader_bytecode bytecodes[2] = {e.vertexBytecode, e.fragmentBytecode};

                const auto pass = ctx.render_pass(renderPass,
                    {
                        .renderTargets =
                            {
                                .colorAttachmentFormats = make_span_initializer<gpu::image_format>({colorInit->format}),
                                .depthFormat = gpu::image_format::undefined,
                                .blendStates = make_span_initializer<gpu::color_blend_attachment_state>({blendState}),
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
                        .primitiveTopology = gpu::primitive_topology::triangle_list,
                        .stageBytecodes = bytecodes,
                    });

                passInstances[i] = pass.get();
                pass.acquire(inCameraBuffer, buffer_usage::uniform);
                pass.acquire(inDepthBuffer, texture_usage::shader_read);
                pass.acquire(inOutShadedImage, texture_usage::render_target_write);
                pass.acquire(e.paramsBuffer, buffer_usage::uniform);
                pass.acquire(e.particlesBuffer, buffer_usage::storage_read);
                pass.acquire(e.aliveListBuffer, buffer_usage::storage_read);
                pass.acquire(e.indirectArgsBuffer, buffer_usage::indirect);
            }
        }

        ctx.reroute(inOutShadedImage, outShadedImage);
    }

    void particle_render::execute(const frame_graph_execute_context& ctx)
    {
        const span emitters = ctx.access(inEmitters);

        if (emitters.empty())
        {
            return;
        }

        const vec2u resolution = ctx.get_resolution(inOutShadedImage);

        const gpu::graphics_attachment colorAttachment{
            .image = ctx.access(inOutShadedImage),
            .loadOp = gpu::attachment_load_op::load,
            .storeOp = gpu::attachment_store_op::store,
        };

        const gpu::graphics_pass_descriptor passDesc{
            .renderOffset = {0, 0},
            .renderResolution = resolution,
            .colorAttachments = {&colorAttachment, 1},
        };

        for (usize i = 0; i < emitters.size(); ++i)
        {
            const auto& e = emitters[i];
            const auto inst = passInstances[i];

            if (!inst)
            {
                continue;
            }

            if (const auto pass = ctx.begin_pass(inst, passDesc))
            {
                ctx.set_viewport(resolution.x, resolution.y);
                ctx.set_scissor(0, 0, resolution.x, resolution.y);

                binding_table bt;
                bt.bind_buffers({
                    {"b_CameraBuffer"_hsv, inCameraBuffer},
                    {"b_Params"_hsv, e.paramsBuffer},
                    {"b_Particles"_hsv, e.particlesBuffer},
                    {"b_AliveList"_hsv, e.aliveListBuffer},
                });
                bt.bind_textures({
                    {"t_InDepthBuffer"_hsv, inDepthBuffer},
                });

                ctx.bind_descriptor_sets(bt);
                ctx.draw_indirect(e.indirectArgsBuffer,
                    offsetof(gpu_particle_indirect_args, vertexCount),
                    1u,
                    sizeof(gpu_particle_indirect_args));
                ctx.end_pass();
            }
        }
    }
}
