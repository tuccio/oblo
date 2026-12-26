#pragma once

#include <oblo/core/dynamic_array.hpp>
#include <oblo/core/span.hpp>
#include <oblo/core/string/string_view.hpp>
#include <oblo/core/types.hpp>
#include <oblo/gpu/enums.hpp>
#include <oblo/gpu/forward.hpp>
#include <oblo/renderer/graph/forward.hpp>
#include <oblo/renderer/graph/pins.hpp>

namespace oblo
{
    template <typename T>
    concept separable_blur_config = requires(T cfg, dynamic_array<f32>& a) {
        { make_separable_blur_kernel(cfg, a) };
        { string_view{T::get_shader_name()} };
    };

    template <separable_blur_config Config>
    struct separable_blur
    {
        static constexpr u32 groupSize = 64;

        pin::texture inSource;
        pin::texture inOutIntermediate;
        pin::texture outBlurred;

        pin::data<Config> inConfig;

        h32<compute_pass> blurPassHR8;
        h32<compute_pass> blurPassVR8;
        h32<compute_pass> blurPassHRG8;
        h32<compute_pass> blurPassVRG8;
        h32<compute_pass_instance> passInstanceH;
        h32<compute_pass_instance> passInstanceV;

        span<const f32> kernel;
        gpu::image_format format{};

        void init(const frame_graph_init_context& ctx);

        void build(const frame_graph_build_context& ctx);

        void execute(const frame_graph_execute_context& ctx);
    };
}