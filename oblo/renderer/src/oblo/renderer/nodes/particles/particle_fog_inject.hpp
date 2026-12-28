#pragma once

#include <oblo/math/vec3u.hpp>
#include <oblo/renderer/data/fog_settings.hpp>
#include <oblo/renderer/graph/forward.hpp>
#include <oblo/renderer/graph/pins.hpp>
#include <oblo/renderer/nodes/particles/particle_types_gpu.hpp>

namespace oblo
{
    struct particle_fog_inject
    {
        pin::buffer inCameraBuffer;
        pin::data<fog_settings> inFogSettings;
        pin::buffer inFogSettingsBuffer;
        pin::texture inOutScatteringVolume;
        pin::texture outScatteringVolume;
        pin::data<span<const particle_emitter_render_item>> inEmitters;

        pin::buffer paramsBuffer;
        pin::buffer clustersBuffer;

        vec3u clusterGridSize{};
        u32 totalClusters{0};
        vec3u fogGridSize{};
        bool active{false};

        h32<compute_pass> clearPass;
        h32<compute_pass> binPass;
        h32<compute_pass> gatherPass;

        h32<compute_pass_instance> clearInstance;
        h32<compute_pass_instance> binInstance;
        h32<compute_pass_instance> gatherInstance;

        void init(const frame_graph_init_context& ctx);
        void build(const frame_graph_build_context& ctx);
        void execute(const frame_graph_execute_context& ctx);
    };
}
