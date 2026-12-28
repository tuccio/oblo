#pragma once

#include <oblo/core/dynamic_array.hpp>
#include <oblo/core/handle.hpp>
#include <oblo/core/unordered_map.hpp>
#include <oblo/gpu/forward.hpp>
#include <oblo/gpu/structs.hpp>

namespace oblo
{
    enum class buffer_access_kind : u8;

    struct lifetime_range
    {
        u32 begin;
        u32 end;
    };

    struct transient_texture_resource;
    struct transient_buffer_resource;

    struct stable_texture_resource;
    struct stable_buffer_resource;

    struct frame_graph_buffer_impl;
    struct frame_graph_texture_impl;

    class resource_pool
    {
    public:
        resource_pool();
        resource_pool(const resource_pool&) = delete;
        resource_pool(resource_pool&&) noexcept = delete;
        ~resource_pool();

        resource_pool& operator=(const resource_pool&) = delete;
        resource_pool& operator=(resource_pool&&) noexcept = delete;

        bool init(gpu::gpu_instance& gpu);
        void shutdown(gpu::gpu_instance& ctx);

        void begin_build();
        void end_build(gpu::gpu_instance& ctx);

        h32<transient_texture_resource> add_transient_texture(
            const gpu::image_descriptor& initializer, lifetime_range range, h64<stable_texture_resource> stableId);

        h32<transient_texture_resource> add_external_texture(gpu::gpu_instance& gpu, h32<gpu::image> externalImage);
        h32<transient_texture_resource> add_external_texture(const frame_graph_texture_impl& t);

        h32<transient_buffer_resource> add_transient_buffer(
            u64 size, flags<gpu::buffer_usage> usage, h64<stable_buffer_resource> stableId);

        void add_transient_texture_usage(h32<transient_texture_resource> transientTexture, gpu::image_usage usage);
        void add_transient_buffer_usage(h32<transient_buffer_resource> transientBuffer, gpu::buffer_usage usage);

        frame_graph_texture_impl get_transient_texture(h32<transient_texture_resource> id) const;
        frame_graph_buffer_impl get_transient_buffer(h32<transient_buffer_resource> id) const;

        bool is_stable(h32<transient_texture_resource> id) const;
        bool is_stable(h32<transient_buffer_resource> id) const;

        bool has_stable_buffer(h64<stable_buffer_resource> id, u64 size, flags<gpu::buffer_usage> usage) const;

        u32 get_frames_alive_count(h32<transient_texture_resource> id) const;
        u32 get_frames_alive_count(h32<transient_buffer_resource> id) const;

        const gpu::image_descriptor& get_initializer(h32<transient_texture_resource> id) const;

        void fetch_texture_tracking(h32<transient_texture_resource> id,
            flags<gpu::pipeline_sync_stage>* stages,
            gpu::image_resource_state* state) const;

        void store_texture_tracking(h32<transient_texture_resource> id,
            flags<gpu::pipeline_sync_stage> stages,
            gpu::image_resource_state state);

        void fetch_buffer_tracking(h32<transient_buffer_resource> id,
            flags<gpu::pipeline_sync_stage>* stages,
            flags<gpu::memory_access_type>* access,
            buffer_access_kind* accessKind) const;

        void store_buffer_tracking(h32<transient_buffer_resource> id,
            flags<gpu::pipeline_sync_stage> stages,
            flags<gpu::memory_access_type> access,
            buffer_access_kind accessKind);

    private:
        h32<transient_texture_resource> add_texture_impl(const frame_graph_texture_impl& t, bool isExternal);

    private:
        struct buffer_resource;
        struct texture_resource;

        struct buffer_pool;

    private:
        void destroy_pool_next_frame(gpu::gpu_instance& ctx);

        void create_textures(gpu::gpu_instance& gpu);
        void create_buffers(gpu::gpu_instance& gpu);

        void acquire_from_pool(gpu::gpu_instance& gpu, texture_resource& resource);
        void acquire_from_pool(gpu::gpu_instance& gpu, buffer_resource& resource);

        void free_stable_textures(gpu::gpu_instance& ctx, u32 unusedFor);
        void free_stable_buffers(gpu::gpu_instance& ctx, u32 unusedFor);

    private:
        struct stable_texture_key
        {
            h64<stable_texture_resource> stableId;
            gpu::image_descriptor descriptor;

            bool operator==(const stable_texture_key& rhs) const;
        };

        struct stable_texture_key_hash
        {
            usize operator()(const stable_texture_key& key) const;
        };

        struct stable_buffer_key
        {
            h64<stable_buffer_resource> stableId;
            flags<gpu::buffer_usage> usage;
            u64 size;

            bool operator==(const stable_buffer_key& rhs) const = default;
        };

        struct stable_buffer_key_hash
        {
            usize operator()(const stable_buffer_key& key) const;
        };

        struct stable_texture;
        struct stable_buffer;

        using stable_textures_map = unordered_map<stable_texture_key, stable_texture, stable_texture_key_hash>;
        using stable_buffers_map = unordered_map<stable_buffer_key, stable_buffer, stable_buffer_key_hash>;

    private:
        dynamic_array<texture_resource> m_textureResources;

        stable_textures_map m_stableTextures;
        stable_buffers_map m_stableBuffers;

        dynamic_array<buffer_resource> m_bufferResources;

        dynamic_array<buffer_pool> m_bufferPools;

        u64 m_bufferChunkSize{};

        h32<gpu::image_pool> m_currentFramePool{};
        dynamic_array<gpu::image_descriptor> m_currentFramePoolDescriptors;
        dynamic_array<h32<gpu::image>> m_currentFramePoolImages;

        u32 m_frame{};
    };
}