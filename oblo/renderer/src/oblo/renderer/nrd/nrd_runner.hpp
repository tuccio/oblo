#pragma once

#include <oblo/core/dynamic_array.hpp>
#include <oblo/core/handle.hpp>
#include <oblo/core/span.hpp>
#include <oblo/core/types.hpp>
#include <oblo/gpu/enums.hpp>
#include <oblo/gpu/forward.hpp>
#include <oblo/math/forward.hpp>
#include <oblo/math/vec2.hpp>
#include <oblo/math/vec2u.hpp>

#include <NRD.h>

namespace oblo
{
    struct nrd_resource_binding
    {
        nrd::ResourceType type;
        h32<gpu::image> image;
        gpu::image_resource_state state;
    };

    vec2 make_nrd_half_res_jitter(u32 frameIndex, bool halfRes);

    nrd::CommonSettings make_nrd_common_settings(vec2u resolution,
        const mat4& view,
        const mat4& projection,
        const mat4& prevView,
        const mat4& prevProjection,
        u32 frameIndex,
        bool resetHistory,
        f32 splitScreen = 0.f,
        vec2 cameraJitter = {},
        vec2 cameraJitterPrev = {});

    class nrd_runner
    {
    public:
        nrd_runner() = default;
        ~nrd_runner();

        nrd_runner(const nrd_runner&) = delete;
        nrd_runner& operator=(const nrd_runner&) = delete;

        bool init(gpu::gpu_instance& gpu, span<const nrd::DenoiserDesc> denoisers);
        void shutdown();

        void resize(vec2u resolution);

        bool set_common_settings(const nrd::CommonSettings& settings);
        bool set_denoiser_settings(nrd::Identifier id, const void* settings);

        void execute(hptr<gpu::command_buffer> cmd,
            span<const nrd::Identifier> identifiers,
            span<const nrd_resource_binding> externalResources,
            const char* profileName);

        bool is_initialized() const
        {
            return m_instance != nullptr;
        }

    private:
        struct pipeline_entry
        {
            h32<gpu::shader_module> shader;
            h32<gpu::bind_group_layout> resourceLayout;
            h32<gpu::compute_pipeline> pipeline;
            bool hasConstantData;
        };

        void destroy_pools();
        bool create_pools(vec2u resolution);

    private:
        gpu::gpu_instance* m_gpu{};
        nrd::Instance* m_instance{};
        vec2u m_resolution{};

        dynamic_array<h32<gpu::sampler>> m_samplers;
        h32<gpu::bind_group_layout> m_commonLayout{};
        bool m_sameDescriptorSpace{};

        dynamic_array<pipeline_entry> m_pipelines;

        dynamic_array<h32<gpu::image>> m_permanentPool;
        dynamic_array<gpu::image_resource_state> m_permanentPoolStates;

        dynamic_array<h32<gpu::image>> m_transientPool;
        dynamic_array<gpu::image_resource_state> m_transientPoolStates;

        h32<gpu::buffer> m_constantBuffer{};
        byte* m_constantBufferMapped{};
        u32 m_constantBufferStride{};
        u32 m_constantBufferMaxSlots{};
        u32 m_constantBufferCursor{};
    };
}
