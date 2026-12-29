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

        u64 compute_graph_pool_key(
            const particle_emitter_data& emitter, u64 spawnHash, u64 updateHash, u64 vertHash, u64 fragHash)
        {
            const u64 words[] = {
                spawnHash,
                updateHash,
                vertHash,
                fragHash,
                u64(emitter.additive),
                u64(emitter.shape),
                u64(emitter.alignment),
            };
            return hash_xxh64(words, sizeof(words));
        }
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

        const auto paramsUploadPass = ctx.transfer_pass();

        struct pool_group
        {
            u64 key{0};
            u32 capacity{0};
            usize firstEmitterIdx{0};
            u64 spawnHash{0};
            u64 updateHash{0};
            u64 vertHash{0};
            u64 fragHash{0};
            u32 totalSpawnCount{0};
            u32 varStride{0};
            u32 nextEmitterIndex{0};
            dynamic_array<gpu_particle_spawn_request> spawnRequests;
            dynamic_array<vec4> emitterVars;
        };

        dynamic_array<pool_group> groups;

        // Group emitters that share the exact same compiled particle graph into a single GPU pool.
        for (usize i = 0; i < emitters.size(); ++i)
        {
            const auto& emitter = emitters[i];
            if (emitter.capacity == 0 || emitter.spawnSpirv.empty() || emitter.updateSpirv.empty() ||
                emitter.renderVertSpirv.empty() || emitter.renderFragSpirv.empty())
            {
                continue;
            }

            const u64 spawnHash = hash_xxh64(emitter.spawnSpirv.data(), emitter.spawnSpirv.size());
            const u64 updateHash = hash_xxh64(emitter.updateSpirv.data(), emitter.updateSpirv.size());
            const u64 vertHash = hash_xxh64(emitter.renderVertSpirv.data(), emitter.renderVertSpirv.size());
            const u64 fragHash = hash_xxh64(emitter.renderFragSpirv.data(), emitter.renderFragSpirv.size());
            const u64 key = compute_graph_pool_key(emitter, spawnHash, updateHash, vertHash, fragHash);

            u32 poolIdx = ~0u;
            for (u32 g = 0; g < u32(groups.size()); ++g)
            {
                if (groups[g].key == key)
                {
                    poolIdx = g;
                    break;
                }
            }

            if (poolIdx == ~0u)
            {
                poolIdx = u32(groups.size());
                groups.push_back(pool_group{
                    .key = key,
                    .capacity = emitter.capacity,
                    .firstEmitterIdx = i,
                    .spawnHash = spawnHash,
                    .updateHash = updateHash,
                    .vertHash = vertHash,
                    .fragHash = fragHash,
                });
            }
            else if (emitter.capacity > groups[poolIdx].capacity)
            {
                groups[poolIdx].capacity = emitter.capacity;
            }

            auto& grp = groups[poolIdx];
            const u32 emitterIndex = grp.nextEmitterIndex++;

            if (grp.varStride == 0 && !emitter.variables.empty())
            {
                grp.varStride = u32(emitter.variables.size());
            }

            for (u32 slot = 0; slot < grp.varStride; ++slot)
            {
                grp.emitterVars.push_back(slot < emitter.variables.size() ? emitter.variables[slot] : vec4{});
            }

            if (emitter.spawnCount > 0)
            {
                grp.totalSpawnCount += emitter.spawnCount;
                grp.spawnRequests.push_back(gpu_particle_spawn_request{
                    .emitterPosition = emitter.position,
                    .prefixSumEnd = grp.totalSpawnCount,
                    .totalTime = emitter.totalTime,
                    .seed = currentFrame * 1664525u + u32(emitter.entityId) * 26699u,
                    .emitterIndex = emitterIndex,
                });
            }
        }

        if (groups.empty())
        {
            ctx.access(outRenderItems) = {};
            return;
        }

        simItems.reserve(groups.size());
        renderItems.reserve(groups.size());
        emitterInstances.resize(groups.size());

        const u32 currIdx = currentFrame & 1u;
        const u32 nextIdx = currIdx ^ 1u;

        // Allocate ONE shared particle pool per unique compiled graph.
        for (u32 g = 0; g < u32(groups.size()); ++g)
        {
            const pool_group& grp = groups[g];
            const auto& rep = emitters[grp.firstEmitterIdx];

            const u64 particlesSize = u64(grp.capacity) * sizeof(gpu_particle);
            const u64 indexListSize = u64(grp.capacity) * sizeof(u32);
            const bool needsInit = !ctx.has_stable_buffer(s_idGen.make_buffer(grp.key, u64{0u}),
                particlesSize,
                buffer_usage::storage_write);

            const auto makeStable = [&](u64 slot, u64 size, buffer_access usage) -> pin::buffer
            {
                return paramsUploadPass.create_dynamic_buffer(
                    {
                        .size = size,
                        .stableId = s_idGen.make_buffer(grp.key, slot),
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
                .deltaTime = rep.deltaTime,
                .totalTime = rep.totalTime,
                .capacity = grp.capacity,
                .frameSeed = currentFrame * 1664525u + u32(grp.key),
                .emitterPosition = rep.position,
                .softFadeDistance = rep.softFadeDistance,
                .spawnCount = grp.totalSpawnCount,
                .shape = rep.shape,
                .alignment = rep.alignment,
                .stretchFactor = rep.stretchFactor,
                .varStride = grp.varStride,
            };

            const auto paramsSpan = span{reinterpret_cast<const byte*>(&params), sizeof(params)};
            const pin::buffer paramsBuf =
                paramsUploadPass.create_dynamic_buffer(ctx.stage_upload(paramsSpan), buffer_usage::uniform);

            if (!grp.spawnRequests.empty())
            {
                emitterInstances[g].spawnRequestsBuffer =
                    paramsUploadPass.create_dynamic_buffer(ctx.stage_upload(as_bytes(span{grp.spawnRequests})),
                        buffer_usage::storage_read);
            }

            if (!grp.emitterVars.empty())
            {
                emitterInstances[g].emitterVarsBuffer =
                    paramsUploadPass.create_dynamic_buffer(ctx.stage_upload(as_bytes(span{grp.emitterVars})),
                        buffer_usage::storage_read);
            }
            else
            {
                static constexpr vec4 dummyVar{0.f, 0.f, 0.f, 0.f};
                emitterInstances[g].emitterVarsBuffer =
                    paramsUploadPass.create_dynamic_buffer(ctx.stage_upload(as_bytes(span{&dummyVar, 1})),
                        buffer_usage::storage_read);
            }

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
                        .data = rep.spawnSpirv,
                        .entryPoint = "main",
                        .contentHash = grp.spawnHash,
                    },
                .updateBytecode =
                    {
                        .format = gpu::shader_module_format::spirv,
                        .data = rep.updateSpirv,
                        .entryPoint = "main",
                        .contentHash = grp.updateHash,
                    },
                .capacity = grp.capacity,
                .spawnCount = grp.totalSpawnCount,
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
                        .data = rep.renderVertSpirv,
                        .entryPoint = "main",
                        .contentHash = grp.vertHash,
                    },
                .fragmentBytecode =
                    {
                        .format = gpu::shader_module_format::spirv,
                        .data = rep.renderFragSpirv,
                        .entryPoint = "main",
                        .contentHash = grp.fragHash,
                    },
                .capacity = grp.capacity,
                .additive = rep.additive,
                .emitLightIntoFog = rep.emitLightIntoFog,
            });
        }

        ctx.access(outRenderItems) = renderItems;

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

        // 1 Update dispatch per unique compiled graph pool.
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
                if (emitterInstances[i].emitterVarsBuffer)
                {
                    pass.acquire(emitterInstances[i].emitterVarsBuffer, buffer_usage::storage_read);
                }
            }
        }

        // 1 batched Spawn dispatch per unique compiled graph pool.
        for (usize i = 0; i < simItems.size(); ++i)
        {
            const auto& e = simItems[i];
            if (!e.spawnBytecode.data.empty() && e.spawnCount > 0 && emitterInstances[i].spawnRequestsBuffer)
            {
                const auto pass = ctx.compute_pass(spawnPass, {.bytecode = e.spawnBytecode});
                emitterInstances[i].spawn = pass.get();
                pass.acquire(e.paramsBuffer, buffer_usage::uniform);
                pass.acquire(e.particlesBuffer, buffer_usage::storage_write);
                pass.acquire(e.deadListBuffer, buffer_usage::storage_write);
                pass.acquire(e.aliveListNextBuffer, buffer_usage::storage_write);
                pass.acquire(e.countersBuffer, buffer_usage::storage_write);
                pass.acquire(emitterInstances[i].spawnRequestsBuffer, buffer_usage::storage_read);
                if (emitterInstances[i].emitterVarsBuffer)
                {
                    pass.acquire(emitterInstances[i].emitterVarsBuffer, buffer_usage::storage_read);
                }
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
                        {"b_EmitterVars"_hsv, inst.emitterVarsBuffer},
                    });

                    ctx.bind_descriptor_sets(bt);
                    ctx.dispatch_compute_indirect(e.indirectArgsBuffer, 0u);
                    ctx.end_pass();
                }
            }
        }

        for (usize i = 0; i < simItems.size(); ++i)
        {
            const auto& e = simItems[i];
            const auto& inst = emitterInstances[i];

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
                        {"b_SpawnRequests"_hsv, inst.spawnRequestsBuffer},
                        {"b_EmitterVars"_hsv, inst.emitterVarsBuffer},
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
