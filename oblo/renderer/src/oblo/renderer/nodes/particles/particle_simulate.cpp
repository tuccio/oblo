#include <oblo/renderer/nodes/particles/particle_simulate.hpp>

#include <oblo/core/hash.hpp>
#include <oblo/core/utility.hpp>
#include <oblo/renderer/draw/binding_table.hpp>
#include <oblo/renderer/draw/compute_pass_initializer.hpp>
#include <oblo/renderer/graph/node_common.hpp>

namespace oblo
{
    namespace
    {
        const stable_id_gen s_idGen{};
    }

    void particle_simulate::init(const frame_graph_init_context& ctx)
    {
        initDeadListPass = ctx.register_compute_pass({
            .name = "Particle Init Dead List",
            .shaderSourcePath = "./vulkan/shaders/particles/particle_init_dead_list.slang",
        });

        spawnPass = ctx.register_compute_pass({
            .name = "Particle Spawn",
            .shaderSourcePath = "",
        });

        updatePass = ctx.register_compute_pass({
            .name = "Particle Update",
            .shaderSourcePath = "",
        });

        buildArgsPass = ctx.register_compute_pass({
            .name = "Particle Build Args",
            .shaderSourcePath = "./vulkan/shaders/particles/particle_build_args.slang",
        });
    }

    void particle_simulate::build(const frame_graph_build_context& ctx)
    {
        const span<const particle_emitter_data> emitters = ctx.access(inEmitters);
        const u32 currentFrame = ctx.get_current_frames_count();

        simItems.clear();
        renderItems.clear();
        emitterInstances.clear();
        initDeadListInstance = {};
        buildArgsInstance = {};

        if (emitters.empty())
        {
            ctx.access(outRenderItems) = {};
            return;
        }

        simItems.reserve(emitters.size());
        renderItems.reserve(emitters.size());

        const auto paramsUploadPass = ctx.transfer_pass();

        for (const auto& emitter : emitters)
        {
            if (emitter.capacity == 0 || emitter.spawnSpirv.empty() || emitter.updateSpirv.empty() ||
                emitter.renderVertSpirv.empty() || emitter.renderFragSpirv.empty())
            {
                continue;
            }

            const u32 currIdx = currentFrame & 1u;
            const u32 nextIdx = currIdx ^ 1u;
            const u64 particlesSize = u64(emitter.capacity) * sizeof(gpu_particle);
            const u64 indexListSize = u64(emitter.capacity) * sizeof(u32);
            const bool needsInit = !ctx.has_stable_buffer(s_idGen.make_buffer(emitter.entityId, u64{0u}),
                particlesSize,
                buffer_usage::storage_write);

            const auto makeStable = [&](u64 slot, u64 size, buffer_access usage) -> pin::buffer
            {
                return paramsUploadPass.create_dynamic_buffer(
                    {
                        .size = size,
                        .stableId = s_idGen.make_buffer(emitter.entityId, slot),
                    },
                    usage);
            };

            const pin::buffer particlesBuf = makeStable(0u, particlesSize, buffer_usage::storage_write);
            const pin::buffer deadListBuf = makeStable(1u, indexListSize, buffer_usage::storage_write);
            const pin::buffer aliveCurrBuf = makeStable(2u + currIdx, indexListSize, buffer_usage::storage_read);
            const pin::buffer aliveNextBuf = makeStable(2u + nextIdx, indexListSize, buffer_usage::storage_write);
            const pin::buffer countersBuf = makeStable(4u, sizeof(gpu_particle_counters), buffer_usage::storage_write);
            const pin::buffer indirectArgsBuf =
                makeStable(5u, sizeof(gpu_particle_indirect_args), buffer_usage::storage_write);

            const gpu_particle_frame_params params{
                .deltaTime = emitter.deltaTime,
                .totalTime = emitter.totalTime,
                .capacity = emitter.capacity,
                .frameSeed = currentFrame * 1664525u + u32(emitter.entityId),
                .emitterPosition = emitter.position,
                .softFadeDistance = emitter.softFadeDistance,
                .spawnCount = emitter.spawnCount,
                .shape = emitter.shape,
                .alignment = emitter.alignment,
                .stretchFactor = emitter.stretchFactor,
            };

            const auto paramsSpan = span{reinterpret_cast<const byte*>(&params), sizeof(params)};
            const pin::buffer paramsBuf =
                paramsUploadPass.create_dynamic_buffer(ctx.stage_upload(paramsSpan), buffer_usage::uniform);

            simItems.push_back({
                .paramsBuffer = paramsBuf,
                .particlesBuffer = particlesBuf,
                .deadListBuffer = deadListBuf,
                .aliveListCurrBuffer = aliveCurrBuf,
                .aliveListNextBuffer = aliveNextBuf,
                .countersBuffer = countersBuf,
                .indirectArgsBuffer = indirectArgsBuf,
                .spawnBytecode =
                    {
                        .format = gpu::shader_module_format::spirv,
                        .data = emitter.spawnSpirv,
                        .entryPoint = "main",
                        .contentHash = hash_xxh64(emitter.spawnSpirv.data(), emitter.spawnSpirv.size()),
                    },
                .updateBytecode =
                    {
                        .format = gpu::shader_module_format::spirv,
                        .data = emitter.updateSpirv,
                        .entryPoint = "main",
                        .contentHash = hash_xxh64(emitter.updateSpirv.data(), emitter.updateSpirv.size()),
                    },
                .capacity = emitter.capacity,
                .spawnCount = emitter.spawnCount,
                .needsInit = needsInit,
            });

            renderItems.push_back(particle_emitter_render_item{
                .paramsBuffer = paramsBuf,
                .particlesBuffer = particlesBuf,
                .aliveListBuffer = aliveNextBuf,
                .indirectArgsBuffer = indirectArgsBuf,
                .vertexBytecode =
                    {
                        .format = gpu::shader_module_format::spirv,
                        .data = emitter.renderVertSpirv,
                        .entryPoint = "main",
                        .contentHash = hash_xxh64(emitter.renderVertSpirv.data(), emitter.renderVertSpirv.size()),
                    },
                .fragmentBytecode =
                    {
                        .format = gpu::shader_module_format::spirv,
                        .data = emitter.renderFragSpirv,
                        .entryPoint = "main",
                        .contentHash = hash_xxh64(emitter.renderFragSpirv.data(), emitter.renderFragSpirv.size()),
                    },
                .capacity = emitter.capacity,
                .additive = emitter.additive,
                .emitLightIntoFog = emitter.emitLightIntoFog,
            });
        }

        ctx.access(outRenderItems) = renderItems;

        if (simItems.empty())
        {
            return;
        }

        emitterInstances.resize(simItems.size());

        bool anyNeedsInit = false;
        for (const auto& e : simItems)
        {
            anyNeedsInit |= e.needsInit;
        }

        if (anyNeedsInit)
        {
            const auto initPass = ctx.compute_pass(initDeadListPass, {});
            initDeadListInstance = initPass.get();

            for (const auto& e : simItems)
            {
                if (!e.needsInit)
                {
                    continue;
                }

                initPass.acquire(e.paramsBuffer, buffer_usage::uniform);
                initPass.acquire(e.deadListBuffer, buffer_usage::storage_write);
                initPass.acquire(e.countersBuffer, buffer_usage::storage_write);
                initPass.acquire(e.indirectArgsBuffer, buffer_usage::indirect);
            }
        }

        for (usize i = 0; i < simItems.size(); ++i)
        {
            const auto& e = simItems[i];

            if (!e.needsInit && !e.updateBytecode.data.empty())
            {
                const auto pass = ctx.compute_pass(updatePass, {.bytecode = e.updateBytecode});
                emitterInstances[i].update = pass.get();
                pass.acquire(e.paramsBuffer, buffer_usage::uniform);
                pass.acquire(e.particlesBuffer, buffer_usage::storage_write);
                pass.acquire(e.deadListBuffer, buffer_usage::storage_write);
                pass.acquire(e.aliveListCurrBuffer, buffer_usage::storage_read);
                pass.acquire(e.aliveListNextBuffer, buffer_usage::storage_write);
                pass.acquire(e.countersBuffer, buffer_usage::storage_write);
                pass.acquire(e.indirectArgsBuffer, buffer_usage::indirect);
            }

            if (!e.spawnBytecode.data.empty() && e.spawnCount > 0)
            {
                const auto pass = ctx.compute_pass(spawnPass, {.bytecode = e.spawnBytecode});
                emitterInstances[i].spawn = pass.get();
                pass.acquire(e.paramsBuffer, buffer_usage::uniform);
                pass.acquire(e.particlesBuffer, buffer_usage::storage_write);
                pass.acquire(e.deadListBuffer, buffer_usage::storage_write);
                pass.acquire(e.aliveListNextBuffer, buffer_usage::storage_write);
                pass.acquire(e.countersBuffer, buffer_usage::storage_write);
            }
        }

        const auto argsPass = ctx.compute_pass(buildArgsPass, {});
        buildArgsInstance = argsPass.get();

        for (const auto& e : simItems)
        {
            argsPass.acquire(e.countersBuffer, buffer_usage::storage_write);
            argsPass.acquire(e.indirectArgsBuffer, buffer_usage::storage_write);
        }
    }

    void particle_simulate::execute(const frame_graph_execute_context& ctx)
    {
        if (simItems.empty())
        {
            return;
        }

        if (initDeadListInstance)
        {
            if (const auto pass = ctx.begin_pass(initDeadListInstance))
            {
                for (const auto& e : simItems)
                {
                    if (!e.needsInit)
                    {
                        continue;
                    }

                    binding_table bt;
                    bt.bind_buffers({
                        {"b_Params"_hsv, e.paramsBuffer},
                        {"b_DeadList"_hsv, e.deadListBuffer},
                        {"b_Counters"_hsv, e.countersBuffer},
                    });

                    ctx.bind_descriptor_sets(bt);
                    ctx.dispatch_compute(round_up_div(e.capacity, 64u), 1u, 1u);
                }

                ctx.end_pass();
            }
        }

        for (usize i = 0; i < simItems.size(); ++i)
        {
            const auto& e = simItems[i];
            const auto& inst = emitterInstances[i];

            if (inst.update)
            {
                if (const auto pass = ctx.begin_pass(inst.update))
                {
                    binding_table bt;
                    bt.bind_buffers({
                        {"b_Params"_hsv, e.paramsBuffer},
                        {"b_Particles"_hsv, e.particlesBuffer},
                        {"b_DeadList"_hsv, e.deadListBuffer},
                        {"b_AliveListCurr"_hsv, e.aliveListCurrBuffer},
                        {"b_AliveListNext"_hsv, e.aliveListNextBuffer},
                        {"b_Counters"_hsv, e.countersBuffer},
                    });

                    ctx.bind_descriptor_sets(bt);
                    ctx.dispatch_compute_indirect(e.indirectArgsBuffer, 0u);
                    ctx.end_pass();
                }
            }

            if (inst.spawn)
            {
                if (const auto pass = ctx.begin_pass(inst.spawn))
                {
                    binding_table bt;
                    bt.bind_buffers({
                        {"b_Params"_hsv, e.paramsBuffer},
                        {"b_Particles"_hsv, e.particlesBuffer},
                        {"b_DeadList"_hsv, e.deadListBuffer},
                        {"b_AliveListCurr"_hsv, e.aliveListNextBuffer},
                        {"b_Counters"_hsv, e.countersBuffer},
                    });

                    ctx.bind_descriptor_sets(bt);
                    ctx.dispatch_compute(round_up_div(e.spawnCount, 64u), 1u, 1u);
                    ctx.end_pass();
                }
            }
        }

        if (buildArgsInstance)
        {
            if (const auto pass = ctx.begin_pass(buildArgsInstance))
            {
                for (const auto& e : simItems)
                {
                    binding_table bt;
                    bt.bind_buffers({
                        {"b_Counters"_hsv, e.countersBuffer},
                        {"b_IndirectArgs"_hsv, e.indirectArgsBuffer},
                    });

                    ctx.bind_descriptor_sets(bt);
                    ctx.dispatch_compute(1u, 1u, 1u);
                }

                ctx.end_pass();
            }
        }
    }
}
