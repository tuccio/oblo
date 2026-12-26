#include <oblo/renderer/nodes/postprocess/tone_mapping_node.hpp>

#include <oblo/math/vec2u.hpp>
#include <oblo/renderer/draw/binding_table.hpp>
#include <oblo/renderer/draw/compute_pass_initializer.hpp>
#include <oblo/renderer/graph/node_common.hpp>

namespace oblo
{
    void tone_mapping_node::init(const frame_graph_init_context& ctx)
    {
        toneMappingPass = ctx.register_compute_pass({
            .name = "Tone-Mapping Pass",
            .shaderSourcePath = "./vulkan/shaders/tone_mapping/tone_mapping.slang",
        });
    }

    void tone_mapping_node::build(const frame_graph_build_context& ctx)
    {
        const auto pass = ctx.compute_pass(toneMappingPass, {});
        toneMappingPassInstance = pass.get();

        const auto hdrInit = ctx.get_current_initializer(inHDR).value_or(texture_init_desc{});

        pass.acquire(inHDR, texture_usage::storage_read);

        pass.create(outLDR,
            texture_resource_initializer{
                .width = hdrInit.width,
                .height = hdrInit.height,
                .format = gpu::image_format::r8g8b8a8_unorm,
            },
            texture_usage::storage_write);
    }

    void tone_mapping_node::execute(const frame_graph_execute_context& ctx)
    {
        binding_table bindingTable;

        bindingTable.bind_textures({
            {"t_InHDR"_hsv, inHDR},
            {"t_OutLDR"_hsv, outLDR},
        });

        if (const auto pass = ctx.begin_pass(toneMappingPassInstance))
        {
            const vec2u resolution = ctx.get_resolution(outLDR);
            const f32 exposure = ctx.access(inExposure);

            ctx.bind_descriptor_sets(bindingTable);
            ctx.push_constants(gpu::shader_stage::compute, 0, as_bytes(span{&exposure, 1}));

            ctx.dispatch_compute(round_up_div(resolution.x, 8u), round_up_div(resolution.y, 8u), 1);

            ctx.end_pass();
        }
    }
}
