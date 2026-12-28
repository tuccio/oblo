#include <oblo/renderer/nodes/particles/particle_fog_inject.hpp>

#include <oblo/renderer/draw/binding_table.hpp>
#include <oblo/renderer/draw/compute_pass_initializer.hpp>
#include <oblo/renderer/graph/node_common.hpp>

namespace oblo
{
    namespace
    {
        constexpr u32 kClusterDownscale = 4u;
        constexpr f32 kFixedPointScale = 1024.f;
        constexpr f32 kDefaultFogIntensity = 1.f;

        struct gpu_particle_fog_params
        {
            u32 clusterGridSize[3];
            u32 totalClusters;
            f32 fixedScale;
            f32 intensity;
            u32 _padding[2];
        };

        struct gpu_particle_fog_cluster
        {
            u32 r;
            u32 g;
            u32 b;
            u32 count;
        };

        static_assert(sizeof(gpu_particle_fog_params) == 32);
        static_assert(sizeof(gpu_particle_fog_cluster) == 16);
    }

    void particle_fog_inject::init(const frame_graph_init_context& ctx)
    {
        clearPass = ctx.register_compute_pass({
            .name = "Particle Fog Clear Clusters",
            .shaderSourcePath = "./vulkan/shaders/particles/particle_fog_clear.slang",
        });

        binPass = ctx.register_compute_pass({
            .name = "Particle Fog Bin Emitters",
            .shaderSourcePath = "./vulkan/shaders/particles/particle_fog_bin.slang",
        });

        gatherPass = ctx.register_compute_pass({
            .name = "Particle Fog Gather",
            .shaderSourcePath = "./vulkan/shaders/particles/particle_fog_gather.slang",
        });
    }

    void particle_fog_inject::build(const frame_graph_build_context& ctx)
    {
        clearInstance = {};
        binInstance = {};
        gatherInstance = {};
        active = false;

        const span emitters = ctx.access(inEmitters);
        const fog_settings& fog = ctx.access(inFogSettings);

        bool anyFogEmitter = false;
        for (const auto& e : emitters)
        {
            if (e.emitLightIntoFog)
            {
                anyFogEmitter = true;
                break;
            }
        }

        const u32 gw = fog.gridWidth;
        const u32 gh = fog.gridHeight;
        const u32 gd = fog.gridDepth;

        if (!anyFogEmitter || fog.density <= 0.f || gw == 0 || gh == 0 || gd == 0)
        {
            ctx.reroute(inOutScatteringVolume, outScatteringVolume);
            return;
        }

        fogGridSize = {gw, gh, gd};
        clusterGridSize = {
            max(1u, round_up_div(gw, kClusterDownscale)),
            max(1u, round_up_div(gh, kClusterDownscale)),
            max(1u, round_up_div(gd, kClusterDownscale)),
        };
        totalClusters = clusterGridSize.x * clusterGridSize.y * clusterGridSize.z;
        active = true;

        const gpu_particle_fog_params params{
            .clusterGridSize = {clusterGridSize.x, clusterGridSize.y, clusterGridSize.z},
            .totalClusters = totalClusters,
            .fixedScale = kFixedPointScale,
            .intensity = kDefaultFogIntensity,
            ._padding = {0u, 0u},
        };

        const auto paramsSpan = span{reinterpret_cast<const byte*>(&params), sizeof(params)};
        const auto uploadPass = ctx.transfer_pass();
        paramsBuffer = uploadPass.create_dynamic_buffer(ctx.stage_upload(paramsSpan), buffer_usage::uniform);

        const auto clear = ctx.compute_pass(clearPass, {});
        clearInstance = clear.get();
        clear.create(clustersBuffer,
            {
                .size = u64(totalClusters) * sizeof(gpu_particle_fog_cluster),
            },
            buffer_usage::storage_write);
        clear.acquire(paramsBuffer, buffer_usage::uniform);

        const auto bin = ctx.compute_pass(binPass, {});
        binInstance = bin.get();
        bin.acquire(inCameraBuffer, buffer_usage::uniform);
        bin.acquire(inFogSettingsBuffer, buffer_usage::uniform);
        bin.acquire(paramsBuffer, buffer_usage::uniform);
        bin.acquire(clustersBuffer, buffer_usage::storage_write);

        for (const auto& e : emitters)
        {
            if (!e.emitLightIntoFog)
            {
                continue;
            }

            bin.acquire(e.paramsBuffer, buffer_usage::uniform);
            bin.acquire(e.particlesBuffer, buffer_usage::storage_read);
            bin.acquire(e.aliveListBuffer, buffer_usage::storage_read);
            bin.acquire(e.indirectArgsBuffer, buffer_usage::indirect);
        }

        const auto gather = ctx.compute_pass(gatherPass, {});
        gatherInstance = gather.get();
        gather.acquire(inFogSettingsBuffer, buffer_usage::uniform);
        gather.acquire(paramsBuffer, buffer_usage::uniform);
        gather.acquire(clustersBuffer, buffer_usage::storage_read);
        gather.acquire(inOutScatteringVolume, texture_usage::storage_write);

        ctx.reroute(inOutScatteringVolume, outScatteringVolume);
    }

    void particle_fog_inject::execute(const frame_graph_execute_context& ctx)
    {
        if (!active)
        {
            return;
        }

        const span emitters = ctx.access(inEmitters);

        if (const auto pass = ctx.begin_pass(clearInstance))
        {
            binding_table bt;
            bt.bind_buffers({
                {"b_FogClusterParams"_hsv, paramsBuffer},
                {"b_Clusters"_hsv, clustersBuffer},
            });
            ctx.bind_descriptor_sets(bt);
            ctx.dispatch_compute(round_up_div(totalClusters, 64u), 1u, 1u);
            ctx.end_pass();
        }

        if (const auto pass = ctx.begin_pass(binInstance))
        {
            for (const auto& e : emitters)
            {
                if (!e.emitLightIntoFog)
                {
                    continue;
                }

                binding_table bt;
                bt.bind_buffers({
                    {"b_CameraBuffer"_hsv, inCameraBuffer},
                    {"b_FogSettings"_hsv, inFogSettingsBuffer},
                    {"b_FogClusterParams"_hsv, paramsBuffer},
                    {"b_Params"_hsv, e.paramsBuffer},
                    {"b_Particles"_hsv, e.particlesBuffer},
                    {"b_AliveList"_hsv, e.aliveListBuffer},
                    {"b_IndirectArgs"_hsv, e.indirectArgsBuffer},
                    {"b_Clusters"_hsv, clustersBuffer},
                });
                ctx.bind_descriptor_sets(bt);
                ctx.dispatch_compute_indirect(e.indirectArgsBuffer, 0u);
            }

            ctx.end_pass();
        }

        if (const auto pass = ctx.begin_pass(gatherInstance))
        {
            binding_table bt;
            bt.bind_buffers({
                {"b_FogSettings"_hsv, inFogSettingsBuffer},
                {"b_FogClusterParams"_hsv, paramsBuffer},
                {"b_Clusters"_hsv, clustersBuffer},
            });
            bt.bind_textures({
                {"t_OutScatteringVolume"_hsv, inOutScatteringVolume},
            });
            ctx.bind_descriptor_sets(bt);
            ctx.dispatch_compute(round_up_div(fogGridSize.x, 4u),
                round_up_div(fogGridSize.y, 4u),
                round_up_div(fogGridSize.z, 4u));
            ctx.end_pass();
        }
    }
}
