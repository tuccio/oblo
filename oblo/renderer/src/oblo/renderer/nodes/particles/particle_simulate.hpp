#pragma once

#include <oblo/core/dynamic_array.hpp>
#include <oblo/core/span.hpp>
#include <oblo/renderer/data/particle_emitter_data.hpp>
#include <oblo/renderer/graph/forward.hpp>
#include <oblo/renderer/graph/pins.hpp>
#include <oblo/renderer/nodes/particles/particle_types_gpu.hpp>

namespace oblo
{
    struct particle_simulate
    {
        pin::data<span<const particle_emitter_data>> inEmitters;
        pin::data<span<const particle_emitter_render_item>> outRenderItems;

        h32<compute_pass> initDeadListPass;
        h32<compute_pass> spawnPass;
        h32<compute_pass> updatePass;
        h32<compute_pass> buildArgsPass;

        h32<compute_pass_instance> initDeadListInstance;
        h32<compute_pass_instance> buildArgsInstance;

        struct pool_instances
        {
            h32<compute_pass_instance> update;
            h32<compute_pass_instance> spawn;
            pin::buffer spawnRequestsBuffer;
            pin::buffer emitterVarsBuffer;
        };

        dynamic_array<particle_emitter_sim_item> simItems;
        dynamic_array<particle_emitter_render_item> renderItems;
        dynamic_array<pool_instances> emitterInstances;

        void init(const frame_graph_init_context& ctx);
        void build(const frame_graph_build_context& ctx);
        void execute(const frame_graph_execute_context& ctx);
    };
}
