#include <oblo/renderer/nodes/surfels/surfel_management.hpp>

#include <oblo/core/allocation_helpers.hpp>
#include <oblo/core/random_generator.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/ecs/handles.hpp>
#include <oblo/math/vec2.hpp>
#include <oblo/math/vec2u.hpp>
#include <oblo/math/vec4.hpp>
#include <oblo/renderer/data/camera_buffer.hpp>
#include <oblo/renderer/data/metrics.hpp>
#include <oblo/renderer/draw/binding_table.hpp>
#include <oblo/renderer/draw/compute_pass_initializer.hpp>
#include <oblo/renderer/draw/raytracing_pass_initializer.hpp>
#include <oblo/renderer/events/gi_reset_event.hpp>
#include <oblo/renderer/graph/compute_utility.hpp>
#include <oblo/renderer/graph/frame_graph_template.hpp>
#include <oblo/renderer/graph/node_common.hpp>

namespace oblo
{
    namespace
    {
        // A single surfel might be inserted in a few neighboring cells in the grid, if it's big enough.
        // We need to account for this when pre-allocating the surfel grid data buffer, so it's more like an average
        // multiplicity than a maximum. Tweaking this value is necessary if we end up over-allocating.
        constexpr u32 g_ExpectedSurfelMultiplicity = 8;

        struct surfel_spawn_data
        {
            ecs::entity entity;
            // TODO (#62): We should handle the mesh changing on the entity (it may invalidate the meshlet id)
            u32 packedMeshletAndTriangleId;
            f32 barycentricU;
            f32 barycentricV;
            u32 spawnTimestamp;
        };

        struct surfel_dynamic_data
        {
            vec3 position;
            f32 radius;
            vec3 normal;
            u32 requestedRays;
        };

        struct surfel_grid_header
        {
            vec3 boundsMin;
            f32 cellSize;
            vec3 boundsMax;
            u32 maxSurfels;
            u32 cellsCountX;
            u32 cellsCountY;
            u32 cellsCountZ;
            u32 currentTimestamp;
            u32 hashMask;
            u32 pad0;
            u32 pad1;
            u32 pad2;
        };

        static_assert(sizeof(surfel_grid_header) == 64);

        struct surfel_grid_cell
        {
            u32 surfelsCount;
            u32 surfelDataBegin;
        };

        struct surfel_tile_data
        {
            f32 worstPixelCoverage;
            surfel_spawn_data spawnData;
        };

        struct surfel_lighting_data
        {
            vec3 irradiance;
            f32 confidence;
        };

        struct surfel_light_estimator_data
        {
            vec3 shortTermMean;
            f32 varianceBasedBlendReduction;
            vec3 variance;
            f32 inconsistency;
        };

        struct hash_map_entry
        {
            u32 state;
            u32 id;
        };

        vec3 calculate_centroid(span<const camera_buffer> cameras)
        {
            if (cameras.empty())
            {
                return vec3{};
            }

            vec3 c{};

            for (const auto& camera : cameras)
            {
                c += camera.position;
            }

            return c / f32(cameras.size());
        }
    }

    void surfel_initializer::init(const frame_graph_init_context& ctx)
    {
        initStackPass = ctx.register_compute_pass({
            .name = "Initialize Surfels Pool",
            .shaderSourcePath = "./vulkan/shaders/surfels/initialize_stack.slang",
        });

        OBLO_ASSERT(initStackPass);

        outputSelector = 0;
    }

    void surfel_initializer::build(const frame_graph_build_context& ctx)
    {
        const auto pass = ctx.compute_pass(initStackPass, {});
        initPassInstance = pass.get();

        const auto gridBounds = ctx.access(inGridBounds);
        const auto gridCellSize = ctx.access(inGridCellSize);
        const auto maxSurfels = ctx.access(inMaxSurfels);

        const auto cellsCountF32 = (gridBounds.max - gridBounds.min) / gridCellSize;
        const auto cellsCount = vec3u{
            .x = u32(std::ceil(cellsCountF32.x)),
            .y = u32(std::ceil(cellsCountF32.y)),
            .z = u32(std::ceil(cellsCountF32.z)),
        };

        ctx.access(outCellsCount) = cellsCount;

        const u32 surfelsHashMapEntries = ctx.access(inGridHashMapEntries);
        const u64 surfelsStackSize = sizeof(u32) * maxSurfels;
        const u64 SurfelsSpawnDataSize = sizeof(surfel_spawn_data) * maxSurfels;
        const u64 surfelsDataSize = sizeof(surfel_dynamic_data) * maxSurfels;
        const u64 surfelsLightingDataSize = sizeof(surfel_lighting_data) * maxSurfels;
        const u64 surfelsLightEstimatorgDataSize = sizeof(surfel_light_estimator_data) * maxSurfels;
        const u64 surfelsGridSize = sizeof(surfel_grid_cell) * surfelsHashMapEntries;
        const u64 surfelsGridHashMapSize = sizeof(hash_map_entry) * surfelsHashMapEntries;
        const u64 surfelsGridDataSize = g_ExpectedSurfelMultiplicity * maxSurfels * sizeof(u32);
        const u64 surfelsLastUsageBufferSize = (maxSurfels) * sizeof(u32);

        // TODO: After creation and initialization happened, the usage could be none to avoid any useless memory barrier
        pass.create(outSurfelsStack,
            buffer_resource_initializer{
                .size = surfelsStackSize,
                .stableId = stable_id_gen{}.make_buffer(0),
            },
            buffer_usage::storage_write);

        pass.create(outSurfelsStackCounter,
            buffer_resource_initializer{
                .size = sizeof(i32),
                .stableId = stable_id_gen{}.make_buffer(0),
            },
            buffer_usage::storage_write);

        pass.create(outSurfelsSpawnData,
            buffer_resource_initializer{
                .size = SurfelsSpawnDataSize,
                .stableId = stable_id_gen{}.make_buffer(0),
            },
            buffer_usage::storage_write);

        pass.create(outSurfelsData,
            buffer_resource_initializer{
                .size = surfelsDataSize,
                .stableId = stable_id_gen{}.make_buffer(0),
            },
            buffer_usage::storage_write);

        pass.create(outSurfelsLastUsage,
            buffer_resource_initializer{
                .size = surfelsLastUsageBufferSize,
                .stableId = stable_id_gen{}.make_buffer(0),
            },
            buffer_usage::storage_write);

        // Probably only one of the two really needs to be stable at a given time
        pass.create(outSurfelsLightingData0,
            buffer_resource_initializer{
                .size = surfelsLightingDataSize,
                .stableId = stable_id_gen{}.make_buffer(0),
            },
            buffer_usage::storage_write);

        pass.create(outSurfelsLightingData1,
            buffer_resource_initializer{
                .size = surfelsLightingDataSize,
                .stableId = stable_id_gen{}.make_buffer(0),
            },
            buffer_usage::storage_write);

        pass.create(outSurfelsLightEstimatorData,
            buffer_resource_initializer{
                .size = surfelsLightEstimatorgDataSize,
                .stableId = stable_id_gen{}.make_buffer(0),
            },
            buffer_usage::storage_write);

        // The grid has to be stable because it goes out as last frame output from here
        pass.create(outSurfelsGrid,
            buffer_resource_initializer{
                .size = surfelsGridSize,
                .stableId = stable_id_gen{}.make_buffer(0),
            },
            buffer_usage::storage_write);

        pass.create(outSurfelsGridHeader,
            buffer_resource_initializer{
                .size = sizeof(surfel_grid_header),
                .stableId = stable_id_gen{}.make_buffer(0),
            },
            buffer_usage::storage_write);

        pass.create(outSurfelsGridData,
            buffer_resource_initializer{
                .size = surfelsGridDataSize,
                .stableId = stable_id_gen{}.make_buffer(0),
            },
            buffer_usage::storage_write);

        pass.create(outSurfelsGridHashMap,
            buffer_resource_initializer{
                .size = surfelsGridHashMapSize,
                .stableId = stable_id_gen{}.make_buffer(0),
            },
            buffer_usage::storage_write);

        // Ping-ping the light buffers: last frame output becomes the input
        const auto inputSelector = outputSelector;
        outputSelector = 1 - outputSelector;

        const pin::buffer lightingDataBuffers[] = {
            outSurfelsLightingData0,
            outSurfelsLightingData1,
        };

        ctx.reroute(lightingDataBuffers[inputSelector], outLastFrameSurfelsLightingData);
        ctx.reroute(lightingDataBuffers[outputSelector], outSurfelsLightingData);

        if (ctx.is_recording_metrics())
        {
            const surfel_metrics initMetrics{};

            pass.create(outSurfelsMetrics,
                buffer_resource_initializer{
                    .size = sizeof(surfel_metrics),
                    .data = as_bytes(span{&initMetrics, 1}),
                },
                buffer_usage::storage_write);

            ctx.register_metrics_buffer<surfel_metrics>(outSurfelsMetrics);
        }
    }

    void surfel_initializer::execute(const frame_graph_execute_context& ctx)
    {
        const bool mustReinitialize = ctx.has_event<gi_reset_event>() ||
            ctx.get_frames_alive_count(outSurfelsStack) == 0 ||
            ctx.get_frames_alive_count(outSurfelsStackCounter) == 0 ||
            ctx.get_frames_alive_count(outSurfelsSpawnData) == 0 || ctx.get_frames_alive_count(outSurfelsData) == 0 ||
            ctx.get_frames_alive_count(outSurfelsLightingData0) == 0 ||
            ctx.get_frames_alive_count(outSurfelsLightingData1) == 0;

        // We only need to initialize the stack once, but we could also run this code to reset surfels
        if (!mustReinitialize)
        {
            return;
        }

        if (!ctx.begin_pass(initPassInstance))
        {
            return;
        }

        binding_table bindings;

        bindings.bind_buffers({
            {"b_SurfelsStack"_hsv, outSurfelsStack},
            {"b_SurfelsStackCounter"_hsv, outSurfelsStackCounter},
            {"b_SurfelsSpawnData"_hsv, outSurfelsSpawnData},
            {"b_SurfelsData"_hsv, outSurfelsData},
            {"b_InSurfelsLighting"_hsv, outSurfelsLightingData0},
            {"b_OutSurfelsLighting"_hsv, outSurfelsLightingData1},
            {"b_OutSurfelsLightEstimator"_hsv, outSurfelsLightEstimatorData},
        });

        ctx.bind_descriptor_sets(bindings);

        const auto subgroupSize = ctx.get_gpu_info().subgroupSize;

        const u32 maxSurfels = ctx.access(inMaxSurfels);
        const auto groups = round_up_div(maxSurfels, subgroupSize);

        ctx.push_constants(gpu::shader_stage::compute, 0, as_bytes(span(&maxSurfels, 1)));

        ctx.dispatch_compute(groups, 1, 1);

        ctx.end_pass();
    }

    void surfel_tiling::init(const frame_graph_init_context& ctx)
    {
        tilingPass = ctx.register_compute_pass({
            .name = "Surfel Tiling",
            .shaderSourcePath = "./vulkan/shaders/surfels/tiling.slang",
        });

        OBLO_ASSERT(tilingPass);
    }

    void surfel_tiling::build(const frame_graph_build_context& ctx)
    {
        randomSeed = ctx.get_random_generator().generate();

        const auto visBufferDesc = ctx.get_current_initializer(inVisibilityBuffer).assert_value_or(texture_init_desc{});

        const u32 tilesX = round_up_div(visBufferDesc.width, tile_size);
        const u32 tilesY = round_up_div(visBufferDesc.height, tile_size);
        const u32 tilesCount = tilesX * tilesY;

        const u32 tilesBufferSize = u32(tilesCount * sizeof(surfel_tile_data));
        u32 currentBufferSize = tilesBufferSize;

        string_builder sb;
        sb.format("TILE_SIZE {}", tile_size);

        const hashed_string_view defines[] = {sb.as<hashed_string_view>()};

        const auto pass = ctx.compute_pass(tilingPass, {.defines = defines});
        tilingPassInstance = pass.get();

        pass.create(outFullTileCoverage,
            buffer_resource_initializer{
                .size = tilesBufferSize,
            },
            buffer_usage::storage_write);

        pass.acquire(inVisibilityBuffer, texture_usage::storage_read);

        pass.acquire(inCameraBuffer, buffer_usage::uniform);
        pass.acquire(inMeshDatabase, buffer_usage::storage_read);

        acquire_instance_tables(ctx, pass, inInstanceTables, inInstanceBuffers, buffer_usage::storage_read);

        if (ctx.has_source(inSurfelsGrid))
        {
            pass.acquire(inSurfelsGrid, buffer_usage::storage_read);
            pass.acquire(inSurfelsGridHeader, buffer_usage::storage_read);
            pass.acquire(inSurfelsGridHashMap, buffer_usage::storage_read);
            pass.acquire(inSurfelsData, buffer_usage::storage_read);
            pass.acquire(inSurfelsGridData, buffer_usage::storage_read);
            pass.acquire(inLastFrameSurfelsLightingData, buffer_usage::storage_read);
        }

        ctx.push(outTileCoverageSink,
            {
                .buffer = outFullTileCoverage,
                .elements = currentBufferSize / u32{sizeof(surfel_tile_data)},
            });

        const vec3 cameraPosition = ctx.access(inCameraData).position;
        ctx.push(outCameraPositionSink, cameraPosition);
    }

    void surfel_tiling::execute(const frame_graph_execute_context& ctx)
    {
        if (ctx.begin_pass(tilingPassInstance))
        {
            binding_table bindingTable;

            const auto resolution = ctx.get_resolution(inVisibilityBuffer);

            const u32 tilesX = round_up_div(resolution.x, tile_size);
            const u32 tilesY = round_up_div(resolution.y, tile_size);

            bindingTable.bind_buffers({
                {"b_InstanceTables"_hsv, inInstanceTables},
                {"b_MeshTables"_hsv, inMeshDatabase},
                {"b_CameraBuffer"_hsv, inCameraBuffer},
                {"b_SurfelsGrid"_hsv, inSurfelsGrid},
                {"b_SurfelsGridHeader"_hsv, inSurfelsGridHeader},
                {"b_SurfelsGridHashMap"_hsv, inSurfelsGridHashMap},
                {"b_SurfelsGridData"_hsv, inSurfelsGridData},
                {"b_SurfelsData"_hsv, inSurfelsData},
                {"b_InSurfelsLighting"_hsv, inLastFrameSurfelsLightingData},
                {"b_OutTileCoverage"_hsv, outFullTileCoverage},
            });

            bindingTable.bind_textures({
                {"t_InVisibilityBuffer"_hsv, inVisibilityBuffer},
            });

            ctx.bind_descriptor_sets(bindingTable);

            ctx.push_constants(gpu::shader_stage::compute, 0, as_bytes(span{&randomSeed, 1}));

            ctx.dispatch_compute(tilesX, tilesY, 1);

            ctx.end_pass();
        }
    }

    void surfel_spawner::init(const frame_graph_init_context& ctx)
    {
        spawnPass = ctx.register_compute_pass({
            .name = "Surfel Spawn",
            .shaderSourcePath = "./vulkan/shaders/surfels/spawn.slang",
        });

        OBLO_ASSERT(spawnPass);
    }

    void surfel_spawner::build(const frame_graph_build_context& ctx)
    {
        const auto pass = ctx.compute_pass(spawnPass, {});
        spawnPassInstance = pass.get();

        const auto tileCoverageSpan = ctx.access(inTileCoverageSink);

        if (tileCoverageSpan.empty())
        {
            return;
        }

        for (const auto& tileCoverage : tileCoverageSpan)
        {
            pass.acquire(tileCoverage.buffer, buffer_usage::storage_read);
        }

        pass.acquire(inOutSurfelsSpawnData, buffer_usage::storage_write);
        pass.acquire(inOutSurfelsData, buffer_usage::storage_write);
        pass.acquire(inOutSurfelsStack, buffer_usage::storage_write);
        pass.acquire(inOutSurfelsStackCounter, buffer_usage::storage_write);
        pass.acquire(inOutSurfelsLastUsage, buffer_usage::storage_write);
        pass.acquire(inOutLastFrameSurfelsLightingData, buffer_usage::storage_write);

        randomSeed = ctx.get_random_generator().generate();
    }

    void surfel_spawner::execute(const frame_graph_execute_context& ctx)
    {
        const auto tileCoverageSpan = ctx.access(inTileCoverageSink);

        if (tileCoverageSpan.empty())
        {
            return;
        }

        if (!ctx.begin_pass(spawnPassInstance))
        {
            return;
        }

        const auto subgroupSize = ctx.get_gpu_info().subgroupSize;

        binding_table bindingTable;
        binding_table perDispatchBindingTable;

        bindingTable.bind_buffers({
            {"b_SurfelsSpawnData"_hsv, inOutSurfelsSpawnData},
            {"b_SurfelsData"_hsv, inOutSurfelsData},
            {"b_SurfelsStack"_hsv, inOutSurfelsStack},
            {"b_SurfelsStackCounter"_hsv, inOutSurfelsStackCounter},
            {"b_SurfelsLastUsage"_hsv, inOutSurfelsLastUsage},
            {"b_InSurfelsLighting"_hsv, inOutLastFrameSurfelsLightingData},
        });

        for (const auto& tileCoverage : tileCoverageSpan)
        {
            perDispatchBindingTable.clear();

            perDispatchBindingTable.bind_buffers({
                {"b_TileCoverage"_hsv, tileCoverage.buffer},
            });

            const binding_table* bindingTables[] = {
                &bindingTable,
                &perDispatchBindingTable,
            };

            ctx.bind_descriptor_sets(bindingTables);

            struct push_constants
            {
                u32 srcElements;
                u32 randomSeed;
                u32 currentTimestamp;
            };

            const push_constants constants{
                .srcElements = tileCoverage.elements,
                .randomSeed = randomSeed,
                .currentTimestamp = ctx.get_current_frames_count(),
            };

            ctx.push_constants(gpu::shader_stage::compute, 0, as_bytes(span{&constants, 1}));

            const u32 groups = round_up_div(tileCoverage.elements, subgroupSize);

            ctx.dispatch_compute(groups, 1, 1);
        }

        ctx.end_pass();
    }

    void surfel_update::init(const frame_graph_init_context& ctx)
    {
        overcoveragePass = ctx.register_compute_pass({
            .name = "Surfels Overcoverage Check",
            .shaderSourcePath = "./vulkan/shaders/surfels/overcoverage.slang",
        });

        clearPass = ctx.register_compute_pass({
            .name = "Clear Surfels Grid",
            .shaderSourcePath = "./vulkan/shaders/surfels/clear_grid.slang",
        });

        updatePass = ctx.register_compute_pass({
            .name = "Surfel Update",
            .shaderSourcePath = "./vulkan/shaders/surfels/update.slang",
            .entryPoint = "main",
        });

        updateMetricsPass = ctx.register_compute_pass({
            .name = "Surfel Update (Metrics)",
            .shaderSourcePath = "./vulkan/shaders/surfels/update.slang",
            .entryPoint = "main_metrics",
        });

        allocatePass = ctx.register_compute_pass({
            .name = "Surfel Grid Allocate",
            .shaderSourcePath = "./vulkan/shaders/surfels/allocate_grid.slang",
            .entryPoint = "main",
        });

        allocateMetricsPass = ctx.register_compute_pass({
            .name = "Surfel Grid Allocate (Metrics)",
            .shaderSourcePath = "./vulkan/shaders/surfels/allocate_grid.slang",
            .entryPoint = "main_metrics",
        });

        fillPass = ctx.register_compute_pass({
            .name = "Surfel Grid Fill",
            .shaderSourcePath = "./vulkan/shaders/surfels/fill_grid.slang",
        });

        OBLO_ASSERT(updatePass);
        OBLO_ASSERT(clearPass);
        OBLO_ASSERT(allocatePass);
        OBLO_ASSERT(fillPass);
    }

    void surfel_update::build(const frame_graph_build_context& ctx)
    {
        const bool withMetrics = ctx.is_recording_metrics();

        string_builder multiplicityDefine;
        multiplicityDefine.format("SURFEL_EXPECTED_MULTIPLICITY {}", g_ExpectedSurfelMultiplicity);

        buffered_array<hashed_string_view, 1> defines;
        defines.emplace_back(multiplicityDefine.as<hashed_string_view>());

        {
            const auto pass = ctx.compute_pass(overcoveragePass, {});
            overcoverageFgPass = pass.get();
            pass.acquire(inOutSurfelsGrid, buffer_usage::storage_read);
            pass.acquire(inOutSurfelsGridHeader, buffer_usage::storage_read);
            pass.acquire(inOutSurfelsGridHashMap, buffer_usage::storage_read);
            pass.acquire(inOutSurfelsGridData, buffer_usage::storage_read);
            pass.acquire(inOutSurfelsData, buffer_usage::storage_read);
            pass.acquire(inOutSurfelsLastUsage, buffer_usage::storage_write);
        }

        {
            const auto pass = ctx.compute_pass(clearPass, {});
            clearFgPass = pass.get();
            pass.acquire(inOutSurfelsGrid, buffer_usage::storage_write);
            pass.acquire(inOutSurfelsGridHeader, buffer_usage::storage_write);
            pass.acquire(inOutSurfelsGridHashMap, buffer_usage::storage_write);

            // TODO (#71) Support for filling buffers on initialization
            const u32 surfelsHashMapEntries = ctx.access(inGridHashMapEntries);

            pass.create(outGridFillBuffer,
                buffer_resource_initializer{
                    .size = sizeof(u32) * surfelsHashMapEntries,
                    .stableId = stable_id_gen{}.make_buffer(0), // It doesn't need to be stable, but this might exceed
                                                               // the chunk size of the monotonic allocator
                },
                buffer_usage::storage_write);

            pass.create(outGridDataCounterBuffer,
                buffer_resource_initializer{
                    .size = sizeof(u32),
                },
                buffer_usage::storage_write);
        }

        {
            const auto pass = ctx.compute_pass(withMetrics ? updateMetricsPass : updatePass,
                {
                    .defines = defines,
                });
            updateFgPass = pass.get();

            pass.acquire(inOutSurfelsGrid, buffer_usage::storage_write);
            pass.acquire(inOutSurfelsGridHeader, buffer_usage::storage_read);
            pass.acquire(inOutSurfelsSpawnData, buffer_usage::storage_write);
            pass.acquire(inOutSurfelsGridHashMap, buffer_usage::storage_write);
            pass.acquire(inOutSurfelsData, buffer_usage::storage_write);
            pass.acquire(inOutSurfelsLastUsage, buffer_usage::storage_read);
            pass.acquire(inOutSurfelsStack, buffer_usage::storage_write);
            pass.acquire(inOutSurfelsStackCounter, buffer_usage::storage_write);
            pass.acquire(inSurfelsLightEstimatorData, buffer_usage::storage_read);

            pass.acquire(inEntitySetBuffer, buffer_usage::storage_read);

            pass.acquire(inMeshDatabase, buffer_usage::storage_read);
            acquire_instance_tables(ctx, pass, inInstanceTables, inInstanceBuffers, buffer_usage::storage_read);

            if (withMetrics)
            {
                pass.acquire(inSurfelsMetrics, buffer_usage::storage_write);
            }
        }

        {
            const auto pass = ctx.compute_pass(withMetrics ? allocateMetricsPass : allocatePass, {.defines = defines});
            allocateFgPass = pass.get();

            pass.acquire(inOutSurfelsGrid, buffer_usage::storage_write);
            pass.acquire(inOutSurfelsGridHeader, buffer_usage::storage_read);
            pass.acquire(outGridDataCounterBuffer, buffer_usage::storage_write);

            if (withMetrics)
            {
                pass.acquire(inSurfelsMetrics, buffer_usage::storage_write);
            }
        }

        {
            const auto pass = ctx.compute_pass(fillPass, {});
            fillFgPass = pass.get();

            pass.acquire(inOutSurfelsData, buffer_usage::storage_read);
            pass.acquire(inOutSurfelsGrid, buffer_usage::storage_read);
            pass.acquire(inOutSurfelsGridHeader, buffer_usage::storage_read);
            pass.acquire(inOutSurfelsGridHashMap, buffer_usage::storage_read);
            pass.acquire(inOutSurfelsGridData, buffer_usage::storage_write);
            pass.acquire(inSurfelsLightEstimatorData, buffer_usage::storage_read);
            pass.acquire(outGridFillBuffer, buffer_usage::storage_write);
        }
    }

    void surfel_update::execute(const frame_graph_execute_context& ctx)
    {
        binding_table bindingTable;

        bindingTable.bind_buffers({
            {"b_SurfelsGrid"_hsv, inOutSurfelsGrid},
            {"b_SurfelsGridHeader"_hsv, inOutSurfelsGridHeader},
            {"b_SurfelsGridData"_hsv, inOutSurfelsGridData},
            {"b_SurfelsGridDataCounter"_hsv, outGridDataCounterBuffer},
            {"b_SurfelsGridHashMap"_hsv, inOutSurfelsGridHashMap},
            {"b_SurfelsGridFill"_hsv, outGridFillBuffer},
            {"b_SurfelsSpawnData"_hsv, inOutSurfelsSpawnData},
            {"b_SurfelsData"_hsv, inOutSurfelsData},
            {"b_SurfelsLastUsage"_hsv, inOutSurfelsLastUsage},
            {"b_SurfelsLightEstimator"_hsv, inSurfelsLightEstimatorData},
            {"b_SurfelsStack"_hsv, inOutSurfelsStack},
            {"b_SurfelsStackCounter"_hsv, inOutSurfelsStackCounter},
            {"b_InstanceTables"_hsv, inInstanceTables},
            {"b_MeshTables"_hsv, inMeshDatabase},
            {"b_EcsEntitySet"_hsv, inEntitySetBuffer},
        });

        if (ctx.is_recording_metrics())
        {
            bindingTable.bind("b_SurfelsMetrics"_hsv, inSurfelsMetrics);
        }

        const auto subgroupSize = ctx.get_gpu_info().subgroupSize;

        const auto maxSurfels = ctx.access(inMaxSurfels);
        const auto centroid = calculate_centroid(ctx.access(inCameras));

        const u32 surfelsHashMapEntries = ctx.access(inGridHashMapEntries);

        if (ctx.begin_pass(overcoverageFgPass))
        {
            ctx.bind_descriptor_sets(bindingTable);

            const u32 groupsX = round_up_div(maxSurfels, subgroupSize);
            ctx.dispatch_compute(groupsX, 1, 1);

            ctx.end_pass();
        }

        const gpu_info& gpuInfo = ctx.get_gpu_info();

        if (ctx.begin_pass(clearFgPass))
        {
            ctx.bind_descriptor_sets(bindingTable);

            const auto gridBounds = ctx.access(inGridBounds);

            const auto gridCellSize = ctx.access(inGridCellSize);
            const auto cellsCount = ctx.access(inCellsCount);

            const surfel_grid_header header{
                .boundsMin = gridBounds.min + centroid,
                .cellSize = gridCellSize,
                .boundsMax = gridBounds.max + centroid,
                .maxSurfels = maxSurfels,
                .cellsCountX = cellsCount.x,
                .cellsCountY = cellsCount.y,
                .cellsCountZ = cellsCount.z,
                .currentTimestamp = ctx.get_current_frames_count(),
                .hashMask = surfelsHashMapEntries - 1,
            };

            const vec3u groups = calculate_group_size_1d(gpuInfo, surfelsHashMapEntries);

            ctx.push_constants(gpu::shader_stage::compute, 0, as_bytes(span(&header, 1)));
            ctx.dispatch_compute(groups.x, groups.y, groups.z);

            ctx.end_pass();
        }

        if (ctx.begin_pass(updateFgPass))
        {
            ctx.bind_descriptor_sets(bindingTable);

            struct push_constants
            {
                vec3 cameraCentroid;
                u32 maxSurfels;
                u32 currentTimestamp;
            };

            const push_constants constants{
                .cameraCentroid = centroid,
                .maxSurfels = maxSurfels,
                .currentTimestamp = ctx.get_current_frames_count(),
            };

            ctx.push_constants(gpu::shader_stage::compute, 0, as_bytes(span(&constants, 1)));

            const vec3u groups = calculate_group_size_1d(gpuInfo, maxSurfels);
            ctx.dispatch_compute(groups.x, groups.y, groups.z);

            ctx.end_pass();
        }

        if (ctx.begin_pass(allocateFgPass))
        {
            ctx.bind_descriptor_sets(bindingTable);

            const vec3u groups = calculate_group_size_1d(gpuInfo, surfelsHashMapEntries);
            ctx.dispatch_compute(groups.x, groups.y, groups.z);

            ctx.end_pass();
        }

        if (ctx.begin_pass(fillFgPass))
        {
            ctx.bind_descriptor_sets(bindingTable);

            const vec3u groups = calculate_group_size_1d(gpuInfo, maxSurfels);
            ctx.dispatch_compute(groups.x, groups.y, groups.z);

            ctx.end_pass();
        }
    }

    void surfel_accumulate_raycount::init(const frame_graph_init_context& ctx)
    {
        reducePass = ctx.register_compute_pass({
            .name = "Surfel Accumulate Ray Count",
            .shaderSourcePath = "./vulkan/shaders/surfels/surfel_raycount.slang",
            .entryPoint = "reduce_surfels",
        });

        reduceUintsPass = ctx.register_compute_pass({
            .name = "Surfel Accumulate Ray Count (Reduce)",
            .shaderSourcePath = "./vulkan/shaders/surfels/surfel_raycount.slang",
            .entryPoint = "reduce_uints",
        });

        const u32 subgroupSize = ctx.get_gpu_info().subgroupSize;
        reductionGroupSize = subgroupSize * subgroupSize;
    }

    struct surfel_accumulate_raycount::subpass_info
    {
        h32<compute_pass_instance> id;
        u32 inputSurfels;
        pin::buffer outputBuffer;
    };

    void surfel_accumulate_raycount::build(const frame_graph_build_context& ctx)
    {
        const u32 maxSurfels = ctx.access(inMaxSurfels);

        const u32 reductionPassesCount = max(1u,
            u32(std::ceilf(f32(log2_round_down_power_of_two(round_up_power_of_two(maxSurfels))) /
                log2_round_down_power_of_two(reductionGroupSize))));

        subpasses = allocate_n_span<subpass_info>(ctx.get_frame_allocator(), reductionPassesCount);

        u32 inputSurfels = maxSurfels;

        for (u32 i = 0; i < reductionPassesCount; ++i)
        {
            const auto pass = ctx.compute_pass(i == 0 ? reducePass : reduceUintsPass, {});

            const auto inputBuffer = i == 0 ? inSurfelsData : subpasses[i - 1].outputBuffer;

            pass.acquire(inputBuffer, buffer_usage::storage_read);

            const u32 outputSurfels = max(inputSurfels / reductionGroupSize, 1u);
            OBLO_ASSERT(inputSurfels > 1 || i == reductionPassesCount - 1);

            const auto outputBuffer = pass.create_dynamic_buffer(
                {
                    .size = u32(sizeof(u32) * outputSurfels),
                },
                buffer_usage::storage_write);

            subpasses[i] = {
                .id = pass.get(),
                .inputSurfels = inputSurfels,
                .outputBuffer = outputBuffer,
            };

            inputSurfels = outputSurfels;
        }

        OBLO_ASSERT(inputSurfels == 1);

        // Output the last buffer from the node
        ctx.access(outTotalRayCount) = subpasses.back().outputBuffer;
    }

    void surfel_accumulate_raycount::execute(const frame_graph_execute_context& ctx)
    {
        OBLO_ASSERT(!subpasses.empty());

        binding_table bindingTable;

        if (ctx.begin_pass(subpasses[0].id))
        {
            bindingTable.clear();

            const auto& subpass = subpasses[0];

            bindingTable.bind_buffers({
                {"b_SurfelsData"_hsv, inSurfelsData},
                {"b_OutBuffer"_hsv, subpass.outputBuffer},
            });

            ctx.bind_descriptor_sets(bindingTable);

            struct push_constants
            {
                u32 inElements;
            };

            const push_constants constants{
                .inElements = subpass.inputSurfels,
            };

            ctx.push_constants(gpu::shader_stage::compute, 0, as_bytes(span{&constants, 1}));

            const u32 groups = round_up_div(constants.inElements, reductionGroupSize);

            ctx.dispatch_compute(groups, 1, 1);

            ctx.end_pass();
        }

        for (usize i = 1; i < subpasses.size(); ++i)
        {
            const auto& subpass = subpasses[i];

            if (ctx.begin_pass(subpass.id))
            {
                bindingTable.clear();

                bindingTable.bind_buffers({
                    {"b_InBuffer"_hsv, subpasses[i - 1].outputBuffer},
                    {"b_OutBuffer"_hsv, subpass.outputBuffer},
                });

                ctx.bind_descriptor_sets(bindingTable);

                struct push_constants
                {
                    u32 inElements;
                };

                const push_constants constants{
                    .inElements = subpass.inputSurfels,
                };

                ctx.push_constants(gpu::shader_stage::compute, 0, as_bytes(span{&constants, 1}));

                const u32 groups = round_up_div(constants.inElements, reductionGroupSize);

                ctx.dispatch_compute(groups, 1, 1);

                ctx.end_pass();
            }
        }
    }

    void surfel_raytracing::init(const frame_graph_init_context& ctx)
    {
        clearRayCounterPass = ctx.register_compute_pass({
            .name = "Surfel Clear Ray Counter",
            .shaderSourcePath = "./vulkan/shaders/surfels/surfel_clear_ray_counter.slang",
        });

        buildRayListPass = ctx.register_compute_pass({
            .name = "Surfel Build Ray List",
            .shaderSourcePath = "./vulkan/shaders/surfels/surfel_build_ray_list.slang",
        });

        rtPass = ctx.register_raytracing_pass({
            .name = "Surfel Ray-Tracing",
            .generation = "./vulkan/shaders/surfels/surfel_raygen.rgen.slang",
            .miss =
                {
                    "./vulkan/shaders/surfels/surfel_skybox.rmiss.slang",
                },
            .hitGroups =
                {
                    {
                        .type = gpu::raytracing_hit_type::triangle,
                        .shaders = {"./vulkan/shaders/surfels/surfel_rayhit.rchit.slang"},
                    },
                },
        });

        resolveLightingPass = ctx.register_compute_pass({
            .name = "Surfel Resolve Lighting",
            .shaderSourcePath = "./vulkan/shaders/surfels/surfel_ray_resolve.slang",
        });
    }

    void surfel_raytracing::build(const frame_graph_build_context& ctx)
    {
        buffered_array<hashed_string_view, 1> defines;

        const bool withMetrics = ctx.is_recording_metrics();

        if (withMetrics)
        {
            defines.emplace_back("SURFEL_METRICS_ENABLED"_hsv);
        }

        const u32 maxSurfels = ctx.access(inMaxSurfels);
        const u32 maxRayPaths = ctx.access(inMaxRayPaths);

        // Pass 1: Clear ray counter
        const auto clearPass = ctx.compute_pass(clearRayCounterPass, {});
        clearRayCounterPassInstance = clearPass.get();
        rayCounterBuffer = clearPass.create_dynamic_buffer(
            {
                .size = u32(sizeof(u32) * 3u),
            },
            buffer_usage::storage_write);

        // Pass 2: Build compact flat ray list (1 ray entry per emitted ray)
        const auto buildPass = ctx.compute_pass(buildRayListPass,
            {
                .defines = defines,
            });
        buildRayListPassInstance = buildPass.get();
        buildPass.acquire(inOutSurfelsData, buffer_usage::storage_read);
        buildPass.acquire(ctx.access(inTotalRayCount), buffer_usage::storage_read);
        buildPass.acquire(rayCounterBuffer, buffer_usage::storage_write);
        buildPass.create(rayToSurfelBuffer,
            buffer_resource_initializer{
                .size = sizeof(u32) * max(1u, maxRayPaths),
                .stableId = stable_id_gen{}.make_buffer(0),
            },
            buffer_usage::storage_write);
        buildPass.create(surfelRayRangesBuffer,
            buffer_resource_initializer{
                .size = sizeof(u32) * 2u * max(1u, maxSurfels),
                .stableId = stable_id_gen{}.make_buffer(0),
            },
            buffer_usage::storage_write);

        if (withMetrics)
        {
            buildPass.acquire(inSurfelsMetrics, buffer_usage::storage_write);
        }

        // Pass 3: Trace 1 ray per thread
        const auto tracePass = ctx.raytracing_pass(rtPass,
            {
                .maxPipelineRayRecursionDepth = 1u,
                .defines = defines,
            });
        rtPassInstance = tracePass.get();

        tracePass.acquire(inOutSurfelsGrid, buffer_usage::storage_read);
        tracePass.acquire(inOutSurfelsGridHeader, buffer_usage::storage_read);
        tracePass.acquire(inOutSurfelsGridHashMap, buffer_usage::storage_read);
        tracePass.acquire(inOutSurfelsGridData, buffer_usage::storage_read);
        tracePass.acquire(inOutSurfelsData, buffer_usage::storage_read);
        tracePass.acquire(inLastFrameSurfelsLightingData, buffer_usage::storage_read);
        tracePass.acquire(rayCounterBuffer, buffer_usage::storage_read);
        tracePass.acquire(rayCounterBuffer, buffer_usage::indirect);
        tracePass.acquire(rayToSurfelBuffer, buffer_usage::storage_read);
        tracePass.acquire(surfelRayRangesBuffer, buffer_usage::storage_read);
        tracePass.create(rayResultsBuffer,
            buffer_resource_initializer{
                .size = u32(sizeof(f32) * 4u * max(1u, maxRayPaths)),
                .stableId = stable_id_gen{}.make_buffer(0),
            },
            buffer_usage::storage_write);

        tracePass.acquire(inOutSurfelsLastUsage, buffer_usage::storage_write);

        tracePass.acquire(inLightConfig, buffer_usage::uniform);
        tracePass.acquire(inLightBuffer, buffer_usage::storage_read);

        tracePass.acquire(inSkyboxSettingsBuffer, buffer_usage::uniform);

        tracePass.acquire(inMeshDatabase, buffer_usage::storage_read);

        acquire_instance_tables(ctx, tracePass, inInstanceTables, inInstanceBuffers, buffer_usage::storage_read);

        if (withMetrics)
        {
            tracePass.acquire(inSurfelsMetrics, buffer_usage::storage_write);
        }

        // Pass 4: Resolve per-surfel lighting and run multiscale mean estimator
        const auto resolvePass = ctx.compute_pass(resolveLightingPass, {});
        resolveLightingPassInstance = resolvePass.get();
        resolvePass.acquire(inOutSurfelsData, buffer_usage::storage_read);
        resolvePass.acquire(inOutSurfelsGrid, buffer_usage::storage_read);
        resolvePass.acquire(inOutSurfelsGridHeader, buffer_usage::storage_read);
        resolvePass.acquire(inOutSurfelsGridHashMap, buffer_usage::storage_read);
        resolvePass.acquire(inOutSurfelsGridData, buffer_usage::storage_read);
        resolvePass.acquire(surfelRayRangesBuffer, buffer_usage::storage_read);
        resolvePass.acquire(rayResultsBuffer, buffer_usage::storage_read);
        resolvePass.acquire(inLastFrameSurfelsLightingData, buffer_usage::storage_read);
        resolvePass.acquire(inOutSurfelsLightingData, buffer_usage::storage_write);
        resolvePass.acquire(inOutSurfelsLightEstimatorData, buffer_usage::storage_write);

        randomSeed = ctx.get_random_generator().generate();
    }

    void surfel_raytracing::execute(const frame_graph_execute_context& ctx)
    {
        const u32 maxSurfels = ctx.access(inMaxSurfels);
        const u32 maxRayPaths = ctx.access(inMaxRayPaths);
        const auto gpuInfo = ctx.get_gpu_info();

        if (ctx.begin_pass(clearRayCounterPassInstance))
        {
            binding_table bindingTable;
            bindingTable.bind_buffers({
                {"b_RayCounter"_hsv, rayCounterBuffer},
            });
            ctx.bind_descriptor_sets(bindingTable);
            ctx.dispatch_compute(1, 1, 1);
            ctx.end_pass();
        }

        if (ctx.begin_pass(buildRayListPassInstance))
        {
            binding_table bindingTable;
            bindingTable.bind_buffers({
                {"b_TotalRayCount"_hsv, ctx.access(inTotalRayCount)},
                {"b_SurfelsData"_hsv, inOutSurfelsData},
                {"b_RayCounter"_hsv, rayCounterBuffer},
                {"b_RayToSurfel"_hsv, rayToSurfelBuffer},
                {"b_SurfelRayRanges"_hsv, surfelRayRangesBuffer},
            });

            if (ctx.is_recording_metrics())
            {
                bindingTable.bind("b_SurfelsMetrics", inSurfelsMetrics);
            }

            const struct push_constants
            {
                u32 maxSurfels;
                u32 maxRayPaths;
                u32 randomSeed;
            } constants{
                .maxSurfels = maxSurfels,
                .maxRayPaths = maxRayPaths,
                .randomSeed = randomSeed,
            };

            ctx.bind_descriptor_sets(bindingTable);
            ctx.push_constants(gpu::shader_stage::compute, 0, as_bytes(span{&constants, 1}));

            const vec3u groups = calculate_group_size_1d(gpuInfo, maxSurfels);
            ctx.dispatch_compute(groups.x, groups.y, groups.z);
            ctx.end_pass();
        }

        if (ctx.begin_pass(rtPassInstance))
        {
            binding_table bindingTable;

            bindingTable.bind_buffers({
                {"b_MeshTables"_hsv, inMeshDatabase},
                {"b_InstanceTables"_hsv, inInstanceTables},
                {"b_LightConfig"_hsv, inLightConfig},
                {"b_LightData"_hsv, inLightBuffer},
                {"b_SkyboxSettings"_hsv, inSkyboxSettingsBuffer},
                {"b_SurfelsGrid"_hsv, inOutSurfelsGrid},
                {"b_SurfelsGridHeader"_hsv, inOutSurfelsGridHeader},
                {"b_SurfelsGridHashMap"_hsv, inOutSurfelsGridHashMap},
                {"b_SurfelsGridData"_hsv, inOutSurfelsGridData},
                {"b_SurfelsData"_hsv, inOutSurfelsData},
                {"b_InSurfelsLighting"_hsv, inLastFrameSurfelsLightingData},
                {"b_SurfelsLastUsage"_hsv, inOutSurfelsLastUsage},
                {"b_RayCounter"_hsv, rayCounterBuffer},
                {"b_RayToSurfel"_hsv, rayToSurfelBuffer},
                {"b_SurfelRayRanges"_hsv, surfelRayRangesBuffer},
                {"b_RayResults"_hsv, rayResultsBuffer},
            });

            bindingTable.bind("u_SceneTLAS"_hsv, inSceneTlas);

            if (ctx.is_recording_metrics())
            {
                bindingTable.bind("b_SurfelsMetrics", inSurfelsMetrics);
            }

            const struct push_constants
            {
                u32 randomSeed;
                f32 giMultiplier;
                u32 maxRayPaths;
            } constants{
                .randomSeed = randomSeed,
                .giMultiplier = ctx.access(inGIMultiplier),
                .maxRayPaths = maxRayPaths,
            };

            ctx.bind_descriptor_sets(bindingTable);
            ctx.push_constants(gpu::shader_stage::raygen, 0, as_bytes(span{&constants, 1}));

            ctx.trace_rays_indirect(rayCounterBuffer, 0);

            ctx.end_pass();
        }

        if (ctx.begin_pass(resolveLightingPassInstance))
        {
            binding_table bindingTable;
            bindingTable.bind_buffers({
                {"b_SurfelsData"_hsv, inOutSurfelsData},
                {"b_SurfelsGrid"_hsv, inOutSurfelsGrid},
                {"b_SurfelsGridHeader"_hsv, inOutSurfelsGridHeader},
                {"b_SurfelsGridHashMap"_hsv, inOutSurfelsGridHashMap},
                {"b_SurfelsGridData"_hsv, inOutSurfelsGridData},
                {"b_InSurfelsLighting"_hsv, inLastFrameSurfelsLightingData},
                {"b_OutSurfelsLighting"_hsv, inOutSurfelsLightingData},
                {"b_OutSurfelsLightEstimator"_hsv, inOutSurfelsLightEstimatorData},
                {"b_SurfelRayRanges"_hsv, surfelRayRangesBuffer},
                {"b_RayResults"_hsv, rayResultsBuffer},
            });

            const struct push_constants
            {
                u32 maxSurfels;
            } constants{
                .maxSurfels = maxSurfels,
            };

            ctx.bind_descriptor_sets(bindingTable);
            ctx.push_constants(gpu::shader_stage::compute, 0, as_bytes(span{&constants, 1}));

            const vec3u groups = calculate_group_size_1d(gpuInfo, maxSurfels);
            ctx.dispatch_compute(groups.x, groups.y, groups.z);
            ctx.end_pass();
        }
    }
}
