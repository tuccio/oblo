#include <oblo/renderer/nodes/particles/particle_simulate.hpp>

#include <oblo/core/utility.hpp>
#include <oblo/gpu/gpu_instance.hpp>
#include <oblo/gpu/structs.hpp>
#include <oblo/renderer/draw/binding_table.hpp>
#include <oblo/renderer/draw/compute_pass_initializer.hpp>
#include <oblo/renderer/graph/node_common.hpp>

namespace oblo
{
    namespace
    {
        constexpr u32 kStaleEmitterFrames = 60u;

        void destroy_emitter_buffers(gpu::gpu_instance& gpu, particle_simulate::emitter_gpu_state& state)
        {
            if (state.particles)
            {
                gpu.destroy(state.particles);
                state.particles = {};
            }

            if (state.deadList)
            {
                gpu.destroy(state.deadList);
                state.deadList = {};
            }

            for (auto& aliveList : state.aliveLists)
            {
                if (aliveList)
                {
                    gpu.destroy(aliveList);
                    aliveList = {};
                }
            }

            if (state.counters)
            {
                gpu.destroy(state.counters);
                state.counters = {};
            }

            if (state.indirectArgs)
            {
                gpu.destroy(state.indirectArgs);
                state.indirectArgs = {};
            }

            state.capacity = 0;
            state.aliveCurrIndex = 0;
            state.needsInit = true;
        }

        bool allocate_emitter_buffers(gpu::gpu_instance& gpu, particle_simulate::emitter_gpu_state& state, u32 capacity)
        {
            destroy_emitter_buffers(gpu, state);

            const auto createStorage = [&gpu](u64 size, flags<gpu::buffer_usage> extraUsages = {}) -> h32<gpu::buffer>
            {
                const auto res = gpu.create_buffer({
                    .size = size,
                    .alignment = 16,
                    .memoryProperties = {gpu::memory_usage::gpu_only},
                    .usages = extraUsages | gpu::buffer_usage::storage,
                });

                return res ? *res : h32<gpu::buffer>{};
            };

            state.particles = createStorage(u64(capacity) * sizeof(gpu_particle));
            state.deadList = createStorage(u64(capacity) * sizeof(u32));
            state.aliveLists[0] = createStorage(u64(capacity) * sizeof(u32));
            state.aliveLists[1] = createStorage(u64(capacity) * sizeof(u32));
            state.counters = createStorage(sizeof(gpu_particle_counters));
            state.indirectArgs = createStorage(sizeof(gpu_particle_indirect_args), gpu::buffer_usage::indirect);

            if (!state.particles || !state.deadList || !state.aliveLists[0] || !state.aliveLists[1] ||
                !state.counters || !state.indirectArgs)
            {
                destroy_emitter_buffers(gpu, state);
                return false;
            }

            state.capacity = capacity;
            state.aliveCurrIndex = 0;
            state.needsInit = true;
            return true;
        }

        u64 fnv1a_64(span<const byte> bytes)
        {
            u64 hash = 14695981039346656037ull;
            for (const byte b : bytes)
            {
                hash ^= u64(b);
                hash *= 1099511628211ull;
            }

            return hash;
        }
    }

    particle_simulate::~particle_simulate()
    {
        if (gpu)
        {
            for (auto& [_, state] : emitterStates)
            {
                destroy_emitter_buffers(*gpu, state);
            }
        }
    }

    void particle_simulate::init(const frame_graph_init_context& ctx)
    {
        gpu = &ctx.get_gpu();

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
        emitterInstances.clear();
        initDeadListInstance = {};
        buildArgsInstance = {};

        if (!emitters.empty() && gpu)
        {
            simItems.reserve(emitters.size());

            const auto paramsUploadPass = ctx.transfer_pass();

            for (const auto& emitter : emitters)
            {
                if (emitter.capacity == 0 || emitter.spawnSpirv.empty() || emitter.updateSpirv.empty() ||
                    emitter.renderVertSpirv.empty() || emitter.renderFragSpirv.empty())
                {
                    continue;
                }

                auto& state = emitterStates[emitter.entityId];
                state.lastUsedFrame = currentFrame;

                if (state.capacity != emitter.capacity)
                {
                    if (!allocate_emitter_buffers(*gpu, state, emitter.capacity))
                    {
                        continue;
                    }
                }

                const u32 currIdx = state.aliveCurrIndex;
                const u32 nextIdx = currIdx ^ 1u;

                const pin::buffer particlesBuf =
                    ctx.register_buffer(state.particles, u64(state.capacity) * sizeof(gpu_particle));
                const pin::buffer deadListBuf = ctx.register_buffer(state.deadList, u64(state.capacity) * sizeof(u32));
                const pin::buffer aliveCurrBuf =
                    ctx.register_buffer(state.aliveLists[currIdx], u64(state.capacity) * sizeof(u32));
                const pin::buffer aliveNextBuf =
                    ctx.register_buffer(state.aliveLists[nextIdx], u64(state.capacity) * sizeof(u32));
                const pin::buffer countersBuf = ctx.register_buffer(state.counters, sizeof(gpu_particle_counters));
                const pin::buffer indirectArgsBuf =
                    ctx.register_buffer(state.indirectArgs, sizeof(gpu_particle_indirect_args));

                const gpu_particle_frame_params params{
                    .deltaTime = emitter.deltaTime,
                    .totalTime = emitter.totalTime,
                    .capacity = emitter.capacity,
                    .frameSeed = currentFrame * 1664525u + u32(emitter.entityId),
                    .emitterPosition = emitter.position,
                    .softFadeDistance = emitter.softFadeDistance,
                    .spawnCount = emitter.spawnCount,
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
                            .contentHash = fnv1a_64(emitter.spawnSpirv),
                        },
                    .updateBytecode =
                        {
                            .format = gpu::shader_module_format::spirv,
                            .data = emitter.updateSpirv,
                            .entryPoint = "main",
                            .contentHash = fnv1a_64(emitter.updateSpirv),
                        },
                    .capacity = emitter.capacity,
                    .spawnCount = emitter.spawnCount,
                    .needsInit = state.needsInit,
                });

                ctx.push(outRenderItems,
                    particle_emitter_render_item{
                        .paramsBuffer = paramsBuf,
                        .particlesBuffer = particlesBuf,
                        .aliveListBuffer = aliveNextBuf,
                        .indirectArgsBuffer = indirectArgsBuf,
                        .vertexBytecode =
                            {
                                .format = gpu::shader_module_format::spirv,
                                .data = emitter.renderVertSpirv,
                                .entryPoint = "main",
                                .contentHash = fnv1a_64(emitter.renderVertSpirv),
                            },
                        .fragmentBytecode =
                            {
                                .format = gpu::shader_module_format::spirv,
                                .data = emitter.renderFragSpirv,
                                .entryPoint = "main",
                                .contentHash = fnv1a_64(emitter.renderFragSpirv),
                            },
                        .additive = emitter.additive,
                    });

                state.aliveCurrIndex = nextIdx;
                state.needsInit = false;
            }

            if (!simItems.empty())
            {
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
        }

        // Destroy GPU buffers for emitters that haven't been seen recently.
        if (gpu)
        {
            for (auto it = emitterStates.begin(); it != emitterStates.end();)
            {
                if (currentFrame > it->second.lastUsedFrame + kStaleEmitterFrames)
                {
                    destroy_emitter_buffers(*gpu, it->second);
                    it = emitterStates.erase(it);
                }
                else
                {
                    ++it;
                }
            }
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
