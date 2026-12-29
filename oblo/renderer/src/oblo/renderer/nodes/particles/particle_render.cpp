#include <oblo/renderer/nodes/particles/particle_render.hpp>

#include <oblo/core/utility.hpp>
#include <oblo/gpu/gpu_instance.hpp>
#include <oblo/gpu/structs.hpp>
#include <oblo/math/vec2u.hpp>
#include <oblo/renderer/draw/binding_table.hpp>
#include <oblo/renderer/draw/compute_pass_initializer.hpp>
#include <oblo/renderer/draw/render_pass_initializer.hpp>
#include <oblo/renderer/graph/node_common.hpp>

namespace oblo
{
    namespace
    {
        constexpr u32 kRadixGroupSize = 256u;
        constexpr u32 kRadixBins = 256u;
        constexpr u32 kRadixPasses = 4u;

        // Vulkan guarantees at least 65,535 workgroups in X (65,535 * 256 = 16.77M particles).
        constexpr u32 kMaxRadixGroups = 65535u;
        constexpr u32 kMaxSortCount = kMaxRadixGroups * kRadixGroupSize;

        struct radix_init_push_constants
        {
            u32 sortCount;
            u32 _padding[3];
        };

        struct radix_pass_push_constants
        {
            u32 sortCount;
            u32 numGroups;
            u32 shift;
            u32 _padding;
        };

        bool is_depth_format(gpu::image_format fmt)
        {
            return fmt == gpu::image_format::d24_unorm_s8_uint || fmt == gpu::image_format::d32_sfloat ||
                fmt == gpu::image_format::d32_sfloat_s8_uint;
        }
    }

    void particle_render::init(const frame_graph_init_context& ctx)
    {
        radixInitPass = ctx.register_compute_pass({
            .name = "Particle Radix Sort Init",
            .shaderSourcePath = "./vulkan/shaders/particles/particle_radix_init.slang",
        });

        radixHistPass = ctx.register_compute_pass({
            .name = "Particle Radix Sort Histogram",
            .shaderSourcePath = "./vulkan/shaders/particles/particle_radix_histogram.slang",
        });

        radixScanPass = ctx.register_compute_pass({
            .name = "Particle Radix Sort Scan",
            .shaderSourcePath = "./vulkan/shaders/particles/particle_radix_scan.slang",
        });

        radixScatterPass = ctx.register_compute_pass({
            .name = "Particle Radix Sort Scatter",
            .shaderSourcePath = "./vulkan/shaders/particles/particle_radix_scatter.slang",
        });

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
        passInstance = {};
        pipelineHandles.clear();
        pipelineHandles.resize(emitters.size());
        sortResources.clear();
        sortResources.resize(emitters.size());
        radixInitInstance = {};
        radixPasses.clear();
        hasDepthAttachment = false;

        const auto colorInit = ctx.get_current_initializer(inOutShadedImage);
        const auto depthInit = ctx.get_current_initializer(inDepthBuffer);
        hasDepthAttachment = depthInit && is_depth_format(depthInit->format);

        if (!emitters.empty() && colorInit)
        {
            bool anySorted = false;
            for (usize i = 0; i < emitters.size(); ++i)
            {
                const auto& e = emitters[i];
                if (!e.additive && e.capacity > 0 && e.capacity <= kMaxSortCount)
                {
                    sortResources[i].sortCount = e.capacity;
                    sortResources[i].numGroups = round_up_div(e.capacity, kRadixGroupSize);
                    sortResources[i].sorted = true;
                    anySorted = true;
                }
            }

            if (anySorted)
            {
                const auto zeroPass = ctx.transfer_pass();
                const u32 zeroBins[kRadixBins]{};
                const auto zeroSpan = span{reinterpret_cast<const byte*>(zeroBins), sizeof(zeroBins)};

                const auto initPass = ctx.compute_pass(radixInitPass, {});
                radixInitInstance = initPass.get();
                initPass.acquire(inCameraBuffer, buffer_usage::uniform);

                for (usize i = 0; i < emitters.size(); ++i)
                {
                    auto& sr = sortResources[i];
                    if (!sr.sorted)
                    {
                        continue;
                    }

                    const auto& e = emitters[i];
                    const u64 elemBytes = u64(sr.sortCount) * sizeof(u32);
                    const u64 groupHistBytes = u64(sr.numGroups) * kRadixBins * sizeof(u32);

                    sr.keysA = initPass.create_dynamic_buffer({.size = elemBytes}, buffer_usage::storage_write);
                    sr.valsA = initPass.create_dynamic_buffer({.size = elemBytes}, buffer_usage::storage_write);
                    sr.keysB = zeroPass.create_dynamic_buffer({.size = elemBytes}, buffer_usage::storage_write);
                    sr.valsB = zeroPass.create_dynamic_buffer({.size = elemBytes}, buffer_usage::storage_write);
                    sr.groupHist =
                        zeroPass.create_dynamic_buffer({.size = groupHistBytes}, buffer_usage::storage_write);
                    sr.globalHist =
                        zeroPass.create_dynamic_buffer(ctx.stage_upload(zeroSpan), buffer_usage::storage_write);

                    initPass.acquire(e.particlesBuffer, buffer_usage::storage_read);
                    initPass.acquire(e.aliveListBuffer, buffer_usage::storage_read);
                    initPass.acquire(e.indirectArgsBuffer, buffer_usage::storage_read);
                }

                radixPasses.resize(kRadixPasses);
                for (u32 passIdx = 0u; passIdx < kRadixPasses; ++passIdx)
                {
                    const bool ping = (passIdx & 1u) == 0u;

                    const auto histPass = ctx.compute_pass(radixHistPass, {});
                    radixPasses[passIdx].hist = histPass.get();

                    const auto scanPass = ctx.compute_pass(radixScanPass, {});
                    radixPasses[passIdx].scan = scanPass.get();

                    const auto scatterPass = ctx.compute_pass(radixScatterPass, {});
                    radixPasses[passIdx].scatter = scatterPass.get();

                    for (usize i = 0; i < emitters.size(); ++i)
                    {
                        const auto& sr = sortResources[i];
                        if (!sr.sorted)
                        {
                            continue;
                        }

                        const pin::buffer keysIn = ping ? sr.keysA : sr.keysB;
                        const pin::buffer valsIn = ping ? sr.valsA : sr.valsB;
                        const pin::buffer keysOut = ping ? sr.keysB : sr.keysA;
                        const pin::buffer valsOut = ping ? sr.valsB : sr.valsA;

                        histPass.acquire(keysIn, buffer_usage::storage_read);
                        histPass.acquire(sr.groupHist, buffer_usage::storage_write);
                        histPass.acquire(sr.globalHist, buffer_usage::storage_write);

                        scanPass.acquire(sr.groupHist, buffer_usage::storage_write);
                        scanPass.acquire(sr.globalHist, buffer_usage::storage_write);

                        scatterPass.acquire(keysIn, buffer_usage::storage_read);
                        scatterPass.acquire(valsIn, buffer_usage::storage_read);
                        scatterPass.acquire(sr.groupHist, buffer_usage::storage_read);
                        scatterPass.acquire(keysOut, buffer_usage::storage_write);
                        scatterPass.acquire(valsOut, buffer_usage::storage_write);
                    }
                }
            }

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

                const render_pipeline_initializer init{
                    .renderTargets =
                        {
                            .colorAttachmentFormats = {&colorInit->format, 1},
                            .depthFormat = hasDepthAttachment ? depthInit->format : gpu::image_format::undefined,
                            .blendStates = {&blendState, 1},
                        },
                    .depthStencilState =
                        {
                            .depthTestEnable = hasDepthAttachment,
                            .depthWriteEnable = false,
                            .depthCompareOp = gpu::compare_op::greater_or_equal, // reverse-Z
                        },
                    .rasterizationState =
                        {
                            .polygonMode = gpu::polygon_mode::fill,
                            .cullMode = {},
                            .lineWidth = 1.f,
                        },
                    .primitiveTopology = gpu::primitive_topology::triangle_list,
                    .stageBytecodes = bytecodes,
                };

                pipelineHandles[i] = ctx.get_or_create_render_pipeline(renderPass, init);
            }

            // Create a single render pass instance and acquire all emitters' resources on it,
            // so the frame graph emits every required barrier upfront before vkCmdBeginRendering.
            bool anyPipeline = false;

            for (const h32 p : pipelineHandles)
            {
                if (p)
                {
                    anyPipeline = true;
                    break;
                }
            }

            if (anyPipeline)
            {
                const auto pass = ctx.render_pass();
                passInstance = pass.get();
                pass.acquire(inCameraBuffer, buffer_usage::uniform);
                pass.acquire(inDepthBuffer,
                    hasDepthAttachment ? texture_usage::depth_stencil_read : texture_usage::shader_read);
                pass.acquire(inOutShadedImage, texture_usage::render_target_write);

                for (usize j = 0; j < emitters.size(); ++j)
                {
                    if (!pipelineHandles[j])
                    {
                        continue;
                    }

                    const auto& em = emitters[j];
                    pass.acquire(em.paramsBuffer, buffer_usage::uniform);
                    pass.acquire(em.particlesBuffer, buffer_usage::storage_read);
                    pass.acquire(sortResources[j].sorted ? sortResources[j].valsA : em.aliveListBuffer,
                        buffer_usage::storage_read);
                    pass.acquire(em.indirectArgsBuffer, buffer_usage::indirect);
                }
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

        if (radixInitInstance)
        {
            if (const auto pass = ctx.begin_pass(radixInitInstance))
            {
                for (usize i = 0; i < emitters.size(); ++i)
                {
                    const auto& sr = sortResources[i];
                    if (!sr.sorted)
                    {
                        continue;
                    }

                    const auto& e = emitters[i];
                    const radix_init_push_constants pc{.sortCount = sr.sortCount};

                    binding_table bt;
                    bt.bind_buffers({
                        {"b_CameraBuffer"_hsv, inCameraBuffer},
                        {"b_Particles"_hsv, e.particlesBuffer},
                        {"b_AliveList"_hsv, e.aliveListBuffer},
                        {"b_IndirectArgs"_hsv, e.indirectArgsBuffer},
                        {"b_KeysOut"_hsv, sr.keysA},
                        {"b_ValsOut"_hsv, sr.valsA},
                    });

                    ctx.bind_descriptor_sets(bt);
                    ctx.push_constants(gpu::shader_stage::compute,
                        0,
                        span{reinterpret_cast<const byte*>(&pc), sizeof(pc)});
                    ctx.dispatch_compute(sr.numGroups, 1u, 1u);
                }

                ctx.end_pass();
            }

            // 4 passes of 8-bit LSD radix sort (ping-pong A <-> B, finishing in A).
            // Each pass has its own frame graph pass instance so barriers are automatic and order is monotonic.
            for (u32 passIdx = 0u; passIdx < kRadixPasses; ++passIdx)
            {
                const u32 shift = passIdx * 8u;
                const bool ping = (passIdx & 1u) == 0u;

                if (const auto pass = ctx.begin_pass(radixPasses[passIdx].hist))
                {
                    for (usize i = 0; i < emitters.size(); ++i)
                    {
                        const auto& sr = sortResources[i];
                        if (!sr.sorted)
                        {
                            continue;
                        }

                        const radix_pass_push_constants pc{
                            .sortCount = sr.sortCount,
                            .numGroups = sr.numGroups,
                            .shift = shift,
                        };

                        binding_table bt;
                        bt.bind_buffers({
                            {"b_KeysIn"_hsv, ping ? sr.keysA : sr.keysB},
                            {"b_GroupHist"_hsv, sr.groupHist},
                            {"b_GlobalHist"_hsv, sr.globalHist},
                        });
                        ctx.bind_descriptor_sets(bt);
                        ctx.push_constants(gpu::shader_stage::compute,
                            0,
                            span{reinterpret_cast<const byte*>(&pc), sizeof(pc)});
                        ctx.dispatch_compute(sr.numGroups, 1u, 1u);
                    }
                    ctx.end_pass();
                }

                if (const auto pass = ctx.begin_pass(radixPasses[passIdx].scan))
                {
                    for (usize i = 0; i < emitters.size(); ++i)
                    {
                        const auto& sr = sortResources[i];
                        if (!sr.sorted)
                        {
                            continue;
                        }

                        const radix_pass_push_constants pc{
                            .sortCount = sr.sortCount,
                            .numGroups = sr.numGroups,
                            .shift = shift,
                        };

                        binding_table bt;
                        bt.bind_buffers({
                            {"b_GroupHist"_hsv, sr.groupHist},
                            {"b_GlobalHist"_hsv, sr.globalHist},
                        });
                        ctx.bind_descriptor_sets(bt);
                        ctx.push_constants(gpu::shader_stage::compute,
                            0,
                            span{reinterpret_cast<const byte*>(&pc), sizeof(pc)});
                        ctx.dispatch_compute(1u, 1u, 1u);
                    }
                    ctx.end_pass();
                }

                if (const auto pass = ctx.begin_pass(radixPasses[passIdx].scatter))
                {
                    for (usize i = 0; i < emitters.size(); ++i)
                    {
                        const auto& sr = sortResources[i];
                        if (!sr.sorted)
                        {
                            continue;
                        }

                        const radix_pass_push_constants pc{
                            .sortCount = sr.sortCount,
                            .numGroups = sr.numGroups,
                            .shift = shift,
                        };

                        binding_table bt;
                        bt.bind_buffers({
                            {"b_KeysIn"_hsv, ping ? sr.keysA : sr.keysB},
                            {"b_ValsIn"_hsv, ping ? sr.valsA : sr.valsB},
                            {"b_GroupOffsets"_hsv, sr.groupHist},
                            {"b_KeysOut"_hsv, ping ? sr.keysB : sr.keysA},
                            {"b_ValsOut"_hsv, ping ? sr.valsB : sr.valsA},
                        });
                        ctx.bind_descriptor_sets(bt);
                        ctx.push_constants(gpu::shader_stage::compute,
                            0,
                            span{reinterpret_cast<const byte*>(&pc), sizeof(pc)});
                        ctx.dispatch_compute(sr.numGroups, 1u, 1u);
                    }
                    ctx.end_pass();
                }
            }
        }

        const vec2u resolution = ctx.get_resolution(inOutShadedImage);

        const gpu::graphics_attachment colorAttachment{
            .image = ctx.access(inOutShadedImage),
            .loadOp = gpu::attachment_load_op::load,
            .storeOp = gpu::attachment_store_op::store,
        };

        const gpu::graphics_attachment depthAttachment{
            .image = ctx.access(inDepthBuffer),
            .loadOp = gpu::attachment_load_op::load,
            .storeOp = gpu::attachment_store_op::none,
        };

        const gpu::graphics_pass_descriptor passDesc{
            .renderOffset = {0, 0},
            .renderResolution = resolution,
            .colorAttachments = {&colorAttachment, 1},
            .depthAttachment =
                hasDepthAttachment ? std::optional<gpu::graphics_attachment>{depthAttachment} : std::nullopt,
        };

        if (!passInstance)
        {
            return;
        }

        if (const auto pass = ctx.begin_pass(passInstance, passDesc, "Particle Render"))
        {
            ctx.set_viewport(resolution.x, resolution.y);
            ctx.set_scissor(0, 0, resolution.x, resolution.y);

            for (usize i = 0; i < emitters.size(); ++i)
            {
                const auto pipeline = pipelineHandles[i];
                if (!pipeline || !ctx.bind_render_pipeline(pipeline))
                {
                    continue;
                }

                const auto& e = emitters[i];
                binding_table bt;
                bt.bind_buffers({
                    {"b_CameraBuffer"_hsv, inCameraBuffer},
                    {"b_Params"_hsv, e.paramsBuffer},
                    {"b_Particles"_hsv, e.particlesBuffer},
                    {"b_AliveList"_hsv, sortResources[i].sorted ? sortResources[i].valsA : e.aliveListBuffer},
                });
                bt.bind_textures({
                    {"t_InDepthBuffer"_hsv, inDepthBuffer},
                });

                ctx.bind_descriptor_sets(bt);
                ctx.draw_indirect(e.indirectArgsBuffer,
                    offsetof(gpu_particle_indirect_args, vertexCount),
                    1u,
                    sizeof(gpu_particle_indirect_args));
            }

            ctx.end_pass();
        }
    }
}
