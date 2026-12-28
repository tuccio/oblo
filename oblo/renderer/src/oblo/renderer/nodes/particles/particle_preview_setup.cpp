#include <oblo/renderer/nodes/particles/particle_preview_setup.hpp>

#include <oblo/gpu/structs.hpp>
#include <oblo/renderer/graph/node_common.hpp>

namespace oblo
{
    void particle_preview_setup::init(const frame_graph_init_context&) {}

    void particle_preview_setup::build(const frame_graph_build_context& ctx)
    {
        const vec2u res = ctx.access(inResolution);
        const u32 w = max(1u, res.x);
        const u32 h = max(1u, res.y);

        const auto& cam = ctx.access(inCameraBuffer);
        const auto camSpan = span{reinterpret_cast<const byte*>(&cam), sizeof(cam)};
        const auto uploadPass = ctx.transfer_pass();
        uploadPass.create(outCameraBuffer, ctx.stage_upload(camSpan), buffer_usage::uniform);

        const auto clearPass = ctx.transfer_pass();
        clearPassInstance = clearPass.get();

        clearPass.create(outColor,
            {
                .width = w,
                .height = h,
                .format = gpu::image_format::r16g16b16a16_sfloat,
                .debugLabel = "Particle Preview Color",
            },
            texture_usage::transfer_destination);

        clearPass.create(outDepth,
            {
                .width = w,
                .height = h,
                .format = gpu::image_format::r32_sfloat,
                .debugLabel = "Particle Preview Depth",
            },
            texture_usage::transfer_destination);
    }

    void particle_preview_setup::execute(const frame_graph_execute_context& ctx)
    {
        if (const auto pass = ctx.begin_pass(clearPassInstance))
        {
            ctx.clear_color_image(outColor, {.f32 = {0.07f, 0.08f, 0.10f, 1.f}});
            ctx.clear_color_image(outDepth, {.f32 = {0.f, 0.f, 0.f, 0.f}});
            ctx.end_pass();
        }
    }
}
