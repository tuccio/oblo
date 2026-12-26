#include <oblo/renderer/nodes/surfels/surfel_debug.hpp>

#include <oblo/core/array_size.hpp>
#include <oblo/core/unreachable.hpp>
#include <oblo/math/constants.hpp>
#include <oblo/renderer/draw/binding_table.hpp>
#include <oblo/renderer/draw/compute_pass_initializer.hpp>
#include <oblo/renderer/graph/node_common.hpp>
#include <oblo/renderer/nodes/surfels/surfel_management.hpp>

namespace oblo
{
    void surfel_debug::init(const frame_graph_init_context& ctx)
    {
        const auto registerMode = [&ctx](string_view entryPoint)
        {
            return ctx.register_compute_pass({
                .name = "GI Debug Pass",
                .shaderSourcePath = "./vulkan/shaders/surfels/surfel_debug_view.slang",
                .entryPoint = entryPoint,
            });
        };

        debugPasses.resize(u32(mode::enum_max));
        debugPasses[u32(mode::surfel_grid_id)] = registerMode("mode_grid_id");
        debugPasses[u32(mode::surfel_lighting)] = registerMode("mode_lighting");
        debugPasses[u32(mode::surfel_raycount)] = registerMode("mode_raycount");
        debugPasses[u32(mode::surfel_inconsistency)] = registerMode("mode_inconsistency");
        debugPasses[u32(mode::surfel_lifetime)] = registerMode("mode_lifetime");
        debugPasses[u32(mode::surfel_tile_coverage)] = registerMode("mode_tile_coverage");
    }

    void surfel_debug::build(const frame_graph_build_context& ctx)
    {
        const mode viewMode = ctx.access(inMode);
        const h32<compute_pass> pass = debugPasses[u32(viewMode)];
        OBLO_ASSERT(pass);

        const auto passBuilder = ctx.compute_pass(pass, {});
        debugPassInstance = passBuilder.get();

        const auto& visBufferInit = ctx.get_current_initializer(inVisibilityBuffer).value();
        const vec2u resolution = {visBufferInit.width, visBufferInit.height};

        passBuilder.acquire(inCameraBuffer, buffer_usage::uniform);

        passBuilder.acquire(inVisibilityBuffer, texture_usage::storage_read);
        passBuilder.acquire(inImage, texture_usage::storage_read);

        passBuilder.create(outDebugImage,
            {
                .width = resolution.x,
                .height = resolution.y,
                .format = gpu::image_format::r8g8b8a8_unorm,
            },
            texture_usage::storage_write);

        passBuilder.acquire(inSurfelsData, buffer_usage::storage_read);
        passBuilder.acquire(inSurfelsSpawnData, buffer_usage::storage_read);
        passBuilder.acquire(inSurfelsGrid, buffer_usage::storage_read);
        passBuilder.acquire(inSurfelsGridHeader, buffer_usage::storage_read);
        passBuilder.acquire(inSurfelsGridHashMap, buffer_usage::storage_read);
        passBuilder.acquire(inSurfelsGridData, buffer_usage::storage_read);
        passBuilder.acquire(inSurfelsLightingData, buffer_usage::storage_read);
        passBuilder.acquire(inSurfelsLightEstimatorData, buffer_usage::storage_read);

        passBuilder.acquire(inMeshDatabase, buffer_usage::storage_read);

        acquire_instance_tables(ctx, passBuilder, inInstanceTables, inInstanceBuffers, buffer_usage::storage_read);

        switch (viewMode)
        {
        case mode::surfel_tile_coverage:
            passBuilder.acquire(inSurfelsTileCoverage, buffer_usage::storage_read);
            break;

        default:
            break;
        }
    }

    void surfel_debug::execute(const frame_graph_execute_context& ctx)
    {
        if (const auto pass = ctx.begin_pass(debugPassInstance))
        {
            binding_table bindingTable;

            bindingTable.bind_buffers({
                {"b_CameraBuffer"_hsv, inCameraBuffer},
                {"b_SurfelsData"_hsv, inSurfelsData},
                {"b_SurfelsSpawnData"_hsv, inSurfelsSpawnData},
                {"b_SurfelsGrid"_hsv, inSurfelsGrid},
                {"b_SurfelsGridHeader"_hsv, inSurfelsGridHeader},
                {"b_SurfelsGridHashMap"_hsv, inSurfelsGridHashMap},
                {"b_SurfelsGridData"_hsv, inSurfelsGridData},
                {"b_InSurfelsLighting"_hsv, inSurfelsLightingData},
                {"b_InstanceTables"_hsv, inInstanceTables},
                {"b_MeshTables"_hsv, inMeshDatabase},
                {"b_CameraBuffer"_hsv, inCameraBuffer},
                {"b_SurfelsLightEstimator"_hsv, inSurfelsLightEstimatorData},
                {"b_InTileCoverage"_hsv, inSurfelsTileCoverage},
            });

            bindingTable.bind_textures({
                {"t_InVisibilityBuffer"_hsv, inVisibilityBuffer},
                {"t_InImage"_hsv, inImage},
                {"t_OutShadedImage"_hsv, outDebugImage},
            });

            const vec2u resolution = ctx.get_resolution(inVisibilityBuffer);

            ctx.bind_descriptor_sets(bindingTable);

            switch (ctx.access(inMode))
            {
            case mode::surfel_tile_coverage:
                ctx.push_constants(gpu::shader_stage::compute, 0, as_bytes(span{&surfel_tiling::tile_size, 1}));
                break;

            default:
                break;
            }

            ctx.dispatch_compute(round_up_div(resolution.x, 8u), round_up_div(resolution.y, 8u), 1);

            ctx.end_pass();
        }
    }
}
