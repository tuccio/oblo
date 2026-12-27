#pragma once

#include <oblo/core/dynamic_array.hpp>
#include <oblo/core/span.hpp>
#include <oblo/core/unordered_map.hpp>
#include <oblo/gpu/forward.hpp>
#include <oblo/renderer/data/particle_emitter_data.hpp>
#include <oblo/renderer/graph/forward.hpp>
#include <oblo/renderer/graph/pins.hpp>
#include <oblo/renderer/nodes/particles/particle_types_gpu.hpp>

namespace oblo
{
    struct particle_simulate
    {
        pin::data<span<const particle_emitter_data>> inEmitters;
        pin::data_sink<particle_emitter_render_item> outRenderItems;

        h32<compute_pass> initDeadListPass;
        h32<compute_pass> spawnPass;
        h32<compute_pass> updatePass;
        h32<compute_pass> buildArgsPass;

        h32<compute_pass_instance> initDeadListInstance;
        h32<compute_pass_instance> buildArgsInstance;

        gpu::gpu_instance* gpu{};

        struct emitter_gpu_state
        {
            h32<gpu::buffer> particles;
            h32<gpu::buffer> deadList;
            h32<gpu::buffer> aliveLists[2];
            h32<gpu::buffer> counters;
            h32<gpu::buffer> indirectArgs;
            u32 capacity{0};
            u32 aliveCurrIndex{0};
            u32 lastUsedFrame{0};
            bool needsInit{true};
        };

        struct emitter_instances
        {
            h32<compute_pass_instance> spawn;
            h32<compute_pass_instance> update;
        };

        unordered_map<u64, emitter_gpu_state> emitterStates;
        dynamic_array<particle_emitter_sim_item> simItems;
        dynamic_array<emitter_instances> emitterInstances;

        ~particle_simulate();

        void init(const frame_graph_init_context& ctx);
        void build(const frame_graph_build_context& ctx);
        void execute(const frame_graph_execute_context& ctx);
    };
}
