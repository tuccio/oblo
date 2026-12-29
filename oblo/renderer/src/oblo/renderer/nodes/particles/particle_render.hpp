#pragma once

#include <oblo/core/dynamic_array.hpp>
#include <oblo/renderer/graph/forward.hpp>
#include <oblo/renderer/graph/pins.hpp>
#include <oblo/renderer/nodes/particles/particle_types_gpu.hpp>

namespace oblo
{
    struct particle_render
    {
        pin::buffer inCameraBuffer;
        pin::texture inDepthBuffer;
        pin::texture inOutShadedImage;
        pin::texture outShadedImage;
        pin::data<span<const particle_emitter_render_item>> inEmitters;

        struct emitter_sort_resources
        {
            pin::buffer keysA;
            pin::buffer keysB;
            pin::buffer valsA;
            pin::buffer valsB;
            pin::buffer groupHist;
            pin::buffer globalHist;
            u32 sortCount{0};
            u32 numGroups{0};
            bool sorted{false};
        };

        h32<compute_pass> radixInitPass;
        h32<compute_pass> radixHistPass;
        h32<compute_pass> radixScanPass;
        h32<compute_pass> radixScatterPass;
        h32<render_pass> renderPass;

        struct radix_pass_instances
        {
            h32<compute_pass_instance> hist;
            h32<compute_pass_instance> scan;
            h32<compute_pass_instance> scatter;
        };

        h32<compute_pass_instance> radixInitInstance;
        dynamic_array<radix_pass_instances> radixPasses;
        h32<render_pass_instance> passInstance;
        dynamic_array<h32<render_pipeline>> pipelineHandles;
        dynamic_array<emitter_sort_resources> sortResources;
        bool hasDepthAttachment{false};

        void init(const frame_graph_init_context& ctx);
        void build(const frame_graph_build_context& ctx);
        void execute(const frame_graph_execute_context& ctx);
    };
}
