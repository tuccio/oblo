#include <oblo/renderer/nodes/particles/particle_simulate.hpp>

#include <oblo/renderer/draw/binding_table.hpp>
#include <oblo/renderer/draw/compute_pass_initializer.hpp>
#include <oblo/renderer/graph/node_common.hpp>

namespace oblo
{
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
        const span emitters = ctx.access(inEmitters);
        emitterInstances.clear();
        initDeadListInstance = {};
        buildArgsInstance = {};

        if (emitters.empty())
        {
            return;
        }

        emitterInstances.resize(emitters.size());

        bool anyNeedsInit = false;

        for (const auto& e : emitters)
        {
            anyNeedsInit |= e.needsInit;
        }

        if (anyNeedsInit)
        {
            const auto initPass = ctx.compute_pass(initDeadListPass, {});
            initDeadListInstance = initPass.get();

            for (const auto& e : emitters)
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

        for (usize i = 0; i < emitters.size(); ++i)
        {
            const auto& e = emitters[i];

            if (!e.spawnBytecode.data.empty() && e.spawnCount > 0)
            {
                const auto pass = ctx.compute_pass(spawnPass, {.bytecode = e.spawnBytecode});
                emitterInstances[i].spawn = pass.get();
                pass.acquire(e.paramsBuffer, buffer_usage::uniform);
                pass.acquire(e.particlesBuffer, buffer_usage::storage_write);
                pass.acquire(e.deadListBuffer, buffer_usage::storage_read);
                pass.acquire(e.aliveListCurrBuffer, buffer_usage::storage_write);
                pass.acquire(e.countersBuffer, buffer_usage::storage_write);
            }

            if (!e.updateBytecode.data.empty())
            {
                const auto pass = ctx.compute_pass(updatePass, {.bytecode = e.updateBytecode});
                emitterInstances[i].update = pass.get();
                pass.acquire(e.paramsBuffer, buffer_usage::uniform);
                pass.acquire(e.particlesBuffer, buffer_usage::storage_write);
                pass.acquire(e.deadListBuffer, buffer_usage::storage_write);
                pass.acquire(e.aliveListCurrBuffer, buffer_usage::storage_read);
                pass.acquire(e.aliveListNextBuffer, buffer_usage::storage_write);
                pass.acquire(e.countersBuffer, buffer_usage::storage_write);
            }
        }

        const auto argsPass = ctx.compute_pass(buildArgsPass, {});
        buildArgsInstance = argsPass.get();

        for (const auto& e : emitters)
        {
            argsPass.acquire(e.countersBuffer, buffer_usage::storage_write);
            argsPass.acquire(e.indirectArgsBuffer, buffer_usage::storage_write);
        }
    }

    void particle_simulate::execute(const frame_graph_execute_context& ctx)
    {
        const span emitters = ctx.access(inEmitters);

        if (emitters.empty())
        {
            return;
        }

        if (initDeadListInstance)
        {
            if (const auto pass = ctx.begin_pass(initDeadListInstance))
            {
                for (const auto& e : emitters)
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

        for (usize i = 0; i < emitters.size(); ++i)
        {
            const auto& e = emitters[i];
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
                        {"b_AliveListCurr"_hsv, e.aliveListCurrBuffer},
                        {"b_Counters"_hsv, e.countersBuffer},
                    });

                    ctx.bind_descriptor_sets(bt);
                    ctx.dispatch_compute(round_up_div(e.spawnCount, 64u), 1u, 1u);
                    ctx.end_pass();
                }
            }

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
        }

        if (buildArgsInstance)
        {
            if (const auto pass = ctx.begin_pass(buildArgsInstance))
            {
                for (const auto& e : emitters)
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
