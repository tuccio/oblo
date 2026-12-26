#include <oblo/renderer/nodes/visibility/material_classify.hpp>

#include <oblo/core/utility.hpp>
#include <oblo/renderer/draw/binding_table.hpp>
#include <oblo/renderer/draw/compute_pass_initializer.hpp>
#include <oblo/renderer/graph/node_common.hpp>

namespace oblo
{
    void material_classify::init(const frame_graph_init_context& ctx)
    {
        classifyPass = ctx.register_compute_pass({
            .name = "Material Classify",
            .shaderSourcePath = "./vulkan/shaders/visibility/material_classify.slang",
        });
    }

    void material_classify::build(const frame_graph_build_context& ctx)
    {
        const auto pass = ctx.compute_pass(classifyPass, {});
        passInstance = pass.get();

        const auto resolution = ctx.access(inResolution);
        const u32 tilesX = round_up_div(resolution.x, 8u);
        const u32 tilesY = round_up_div(resolution.y, 8u);
        const u32 maxTiles = max(tilesX * tilesY, 1u);
        const u32 tileBufferSize = maxTiles * sizeof(u32);

        acquire_instance_tables(ctx, pass, inInstanceTables, inInstanceBuffers, buffer_usage::storage_read);
        pass.acquire(inVisibilityBuffer, texture_usage::storage_read);

        static constexpr u32 kInitialIndirectArgs[] = {
            0u, 1u, 1u, // Standard
            0u, 1u, 1u, // Layered
            0u, 1u, 1u, // SSS
            0u, 1u, 1u, // Glass
            0u, 1u, 1u, // Coat
        };

        pass.create(outIndirectArgs,
            {
                .size = sizeof(kInitialIndirectArgs),
                .data = as_bytes(span{kInitialIndirectArgs}),
            },
            buffer_usage::storage_write);

        pass.create(outStandardTiles, {.size = tileBufferSize}, buffer_usage::storage_write);
        pass.create(outLayeredTiles, {.size = tileBufferSize}, buffer_usage::storage_write);
        pass.create(outSSSTiles, {.size = tileBufferSize}, buffer_usage::storage_write);
        pass.create(outGlassTiles, {.size = tileBufferSize}, buffer_usage::storage_write);
        pass.create(outCoatTiles, {.size = tileBufferSize}, buffer_usage::storage_write);
    }

    void material_classify::execute(const frame_graph_execute_context& ctx)
    {
        const auto resolution = ctx.access(inResolution);
        const u32 gx = round_up_div(resolution.x, 8u);
        const u32 gy = round_up_div(resolution.y, 8u);

        binding_table bindingTable;

        bindingTable.bind_buffers({
            {"b_InstanceTables"_hsv, inInstanceTables},
            {"b_IndirectArgs"_hsv, outIndirectArgs},
            {"b_StandardTiles"_hsv, outStandardTiles},
            {"b_LayeredTiles"_hsv, outLayeredTiles},
            {"b_SSSTiles"_hsv, outSSSTiles},
            {"b_GlassTiles"_hsv, outGlassTiles},
            {"b_CoatTiles"_hsv, outCoatTiles},
        });

        bindingTable.bind_textures({
            {"t_InVisibilityBuffer"_hsv, inVisibilityBuffer},
        });

        if (const auto pass = ctx.begin_pass(passInstance))
        {
            ctx.bind_descriptor_sets(bindingTable);
            ctx.dispatch_compute(gx, gy, 1);
            ctx.end_pass();
        }
    }
}
