#include <oblo/renderer/graph/resource_pool.hpp>

#include <oblo/core/array_size.hpp>
#include <oblo/core/reflection/struct_compare.hpp>
#include <oblo/core/reflection/struct_hash.hpp>
#include <oblo/core/string/debug_label.hpp>
#include <oblo/gpu/gpu_instance.hpp>
#include <oblo/gpu/structs.hpp>
#include <oblo/gpu/vulkan/utility/convert_enum.hpp>
#include <oblo/gpu/vulkan/utility/image_utils.hpp>
#include <oblo/gpu/vulkan/vulkan_instance.hpp>
#include <oblo/renderer/draw/monotonic_gbu_buffer.hpp>
#include <oblo/renderer/graph/frame_graph_resources_impl.hpp>

// For the sake of pooling textures, we ignore the debug labels
template <>
struct oblo::equal_to<oblo::debug_label>
{
    bool operator()(const oblo::debug_label&, const oblo::debug_label&) const
    {
        return true;
    }
};

template <>
struct std::hash<oblo::debug_label>
{
    size_t operator()(const oblo::debug_label&) const
    {
        return 0;
    }
};

namespace oblo
{
    namespace
    {
        constexpr u32 FramesBeforeDeletingStableResources{8};
    }

    struct resource_pool::texture_resource
    {
        h32<gpu::image> handle{};
        gpu::image_descriptor descriptor;
        lifetime_range range;
        h32<stable_texture_resource> stableId;
        u32 framesAlive;
        bool isExternal;
    };

    struct resource_pool::buffer_resource
    {
        u64 offset;
        u64 size;
        flags<gpu::buffer_usage> usage;
        h32<gpu::buffer> buffer;
        h32<stable_buffer_resource> stableId;
        u32 framesAlive;
        bool isExternal;
    };

    struct resource_pool::buffer_pool
    {
        monotonic_gpu_buffer buffer;
        flags<gpu::buffer_usage> usage;
    };

    struct resource_pool::stable_texture
    {
        h32<gpu::image> allocatedImage{};
        u32 creationTime;
        u32 lastUsedTime;

        flags<gpu::pipeline_sync_stage> previousStages{gpu::pipeline_sync_stage::top_of_pipeline};
        gpu::image_resource_state previousState{gpu::image_resource_state::undefined};
    };

    struct resource_pool::stable_buffer
    {
        h32<gpu::buffer> allocatedBuffer{};
        u32 creationTime;
        u32 lastUsedTime;

        flags<gpu::pipeline_sync_stage> previousStages{};
        flags<gpu::memory_access_type> previousAccess{};

        buffer_access_kind previousAccessKind{};
    };

    resource_pool::resource_pool() = default;

    resource_pool::~resource_pool() = default;

    bool resource_pool::init(gpu::gpu_instance& gpu)
    {
        auto* const vk = dynamic_cast<gpu::gpu_instance*>(&gpu);

        if (!vk)
        {
            return false;
        }

        constexpr u32 bufferChunkSize{4u << 20};

        struct buffer_pool_desc
        {
            flags<gpu::buffer_usage> flags;
            u16 alignment;
        };

        const gpu::device_info info = gpu.get_device_info();

        const buffer_pool_desc descs[] = {
            {
                .flags = gpu::buffer_usage::transfer_destination | gpu::buffer_usage::uniform,
                .alignment = narrow_cast<u16>(info.minUniformBufferOffsetAlignment),
            },
            {
                .flags = gpu::buffer_usage::transfer_source | gpu::buffer_usage::transfer_destination |
                    gpu::buffer_usage::index | gpu::buffer_usage::storage | gpu::buffer_usage::device_address,
                .alignment = narrow_cast<u16>(info.minStorageBufferOffsetAlignment),
            },
            {
                .flags = gpu::buffer_usage::transfer_source | gpu::buffer_usage::transfer_destination |
                    gpu::buffer_usage::storage | gpu::buffer_usage::indirect | gpu::buffer_usage::device_address,
                .alignment =
                    narrow_cast<u16>(info.minStorageBufferOffsetAlignment), // TODO: Is there a min indirect alignment?
            },
        };

        m_bufferChunkSize = bufferChunkSize;
        m_bufferPools.reserve(array_size(descs));

        for (const auto& desc : descs)
        {
            auto& pool = m_bufferPools.emplace_back();
            pool.usage = desc.flags;
            pool.buffer.init(desc.flags, gpu::memory_usage::gpu_only, desc.alignment, bufferChunkSize);
        }

        return true;
    }

    void resource_pool::shutdown(gpu::gpu_instance& ctx)
    {
        destroy_pool_next_frame(ctx);
        free_stable_textures(ctx, 0);
        free_stable_buffers(ctx, 0);

        for (auto& pool : m_bufferPools)
        {
            pool.buffer.shutdown(ctx);
        }
    }

    void resource_pool::begin_build()
    {
        ++m_frame;

        m_textureResources.clear();

        for (auto& pool : m_bufferPools)
        {
            pool.buffer.restore_all();
        }

        m_bufferResources.clear();
    }

    void resource_pool::end_build(gpu::gpu_instance& gpu)
    {
        create_textures(gpu);
        create_buffers(gpu);

        free_stable_textures(gpu, FramesBeforeDeletingStableResources);
        free_stable_buffers(gpu, FramesBeforeDeletingStableResources);
    }

    h32<transient_texture_resource> resource_pool::add_transient_texture(
        const gpu::image_descriptor& descriptor, lifetime_range range, h32<stable_texture_resource> stableId)
    {
        const auto id = u32(m_textureResources.size());

        m_textureResources.push_back({
            .descriptor = descriptor,
            .range = range,
            .stableId = stableId,
        });

        return h32<transient_texture_resource>{id + 1};
    }

    h32<transient_texture_resource> resource_pool::add_texture_impl(const frame_graph_texture_impl& t, bool isExternal)
    {
        OBLO_ASSERT(t.handle);
        const auto id = m_textureResources.size32();

        m_textureResources.push_back({
            .handle = t.handle,
            .descriptor = t.descriptor,
            .isExternal = isExternal,
        });

        return h32<transient_texture_resource>{id + 1};
    }

    h32<transient_texture_resource> resource_pool::add_external_texture(gpu::gpu_instance& gpu,
        h32<gpu::image> externalImage)
    {
        OBLO_ASSERT(externalImage);

        const frame_graph_texture_impl t{
            .handle = externalImage,
            .descriptor = gpu.get_image_descriptor(externalImage),
        };

        return add_texture_impl(t, true);
    }

    h32<transient_texture_resource> resource_pool::add_external_texture(const frame_graph_texture_impl& t)
    {
        return add_texture_impl(t, true);
    }

    h32<transient_buffer_resource> resource_pool::add_transient_buffer(
        u64 size, flags<gpu::buffer_usage> usage, h32<stable_buffer_resource> stableId)
    {
        OBLO_ASSERT(stableId || size <= m_bufferChunkSize,
            "Transient buffer size exceeds monotonic GPU buffer chunk size");

        const auto id = u32(m_bufferResources.size());

        m_bufferResources.push_back({
            .size = size,
            .usage = usage,
            .stableId = stableId,
        });

        return h32<transient_buffer_resource>{id + 1};
    }

    h32<transient_buffer_resource> resource_pool::add_external_buffer(h32<gpu::buffer> externalBuffer, u64 size)
    {
        OBLO_ASSERT(externalBuffer);

        const auto id = u32(m_bufferResources.size());

        m_bufferResources.push_back({
            .offset = 0,
            .size = size,
            .buffer = externalBuffer,
            .isExternal = true,
        });

        return h32<transient_buffer_resource>{id + 1};
    }

    void resource_pool::add_transient_texture_usage(h32<transient_texture_resource> transientTexture,
        gpu::image_usage usage)
    {
        OBLO_ASSERT(transientTexture);
        m_textureResources[transientTexture.value - 1].descriptor.usages |= usage;
    }

    void resource_pool::add_transient_buffer_usage(h32<transient_buffer_resource> transientBuffer,
        gpu::buffer_usage usage)
    {
        OBLO_ASSERT(transientBuffer);
        m_bufferResources[transientBuffer.value - 1].usage |= usage;
    }

    frame_graph_texture_impl resource_pool::get_transient_texture(h32<transient_texture_resource> id) const
    {
        OBLO_ASSERT(id);
        auto& resource = m_textureResources[id.value - 1];

        return {
            .handle = resource.handle,
            .descriptor = resource.descriptor,
        };
    }

    frame_graph_buffer_impl resource_pool::get_transient_buffer(h32<transient_buffer_resource> id) const
    {
        OBLO_ASSERT(id);
        auto& resource = m_bufferResources[id.value - 1];

        return {
            .handle = resource.buffer,
            .offset = resource.offset,
            .size = resource.size,
        };
    }

    bool resource_pool::is_stable(h32<transient_texture_resource> id) const
    {
        OBLO_ASSERT(id);
        auto& resource = m_textureResources[id.value - 1];
        return bool{resource.stableId};
    }

    bool resource_pool::is_stable(h32<transient_buffer_resource> id) const
    {
        OBLO_ASSERT(id);
        auto& resource = m_bufferResources[id.value - 1];
        return bool{resource.stableId};
    }

    u32 resource_pool::get_frames_alive_count(h32<transient_texture_resource> id) const
    {
        OBLO_ASSERT(id);
        auto& resource = m_textureResources[id.value - 1];
        return resource.framesAlive;
    }

    u32 resource_pool::get_frames_alive_count(h32<transient_buffer_resource> id) const
    {
        OBLO_ASSERT(id);
        auto& resource = m_bufferResources[id.value - 1];
        return resource.framesAlive;
    }

    const gpu::image_descriptor& resource_pool::get_initializer(h32<transient_texture_resource> id) const
    {
        OBLO_ASSERT(id);
        auto& resource = m_textureResources[id.value - 1];
        return resource.descriptor;
    }

    void resource_pool::fetch_texture_tracking(h32<transient_texture_resource> id,
        flags<gpu::pipeline_sync_stage>* stages,
        gpu::image_resource_state* state) const
    {
        OBLO_ASSERT(id);
        auto& resource = m_textureResources[id.value - 1];
        OBLO_ASSERT(resource.stableId);

        const auto& stableTexture = m_stableTextures.at(stable_texture_key{
            .stableId = resource.stableId,
            .descriptor = resource.descriptor,
        });

        *stages = stableTexture.previousStages;
        *state = stableTexture.previousState;
    }

    void resource_pool::store_texture_tracking(
        h32<transient_texture_resource> id, flags<gpu::pipeline_sync_stage> stages, gpu::image_resource_state state)
    {
        OBLO_ASSERT(id);
        auto& resource = m_textureResources[id.value - 1];
        OBLO_ASSERT(resource.stableId);

        auto& stableTexture = m_stableTextures.at(stable_texture_key{
            .stableId = resource.stableId,
            .descriptor = resource.descriptor,
        });

        stableTexture.previousStages = stages;
        stableTexture.previousState = state;
    }

    void resource_pool::fetch_buffer_tracking(h32<transient_buffer_resource> id,
        flags<gpu::pipeline_sync_stage>* stages,
        flags<gpu::memory_access_type>* access,
        buffer_access_kind* accessKind) const
    {
        OBLO_ASSERT(id);
        auto& resource = m_bufferResources[id.value - 1];
        OBLO_ASSERT(resource.stableId);

        const auto& stableBuffer = m_stableBuffers.at(stable_buffer_key{
            .stableId = resource.stableId,
            .usage = resource.usage,
            .size = resource.size,
        });

        *stages = stableBuffer.previousStages;
        *access = stableBuffer.previousAccess;
        *accessKind = stableBuffer.previousAccessKind;
    }

    void resource_pool::store_buffer_tracking(h32<transient_buffer_resource> id,
        flags<gpu::pipeline_sync_stage> stages,
        flags<gpu::memory_access_type> access,
        buffer_access_kind accessKind)
    {
        OBLO_ASSERT(id);
        auto& resource = m_bufferResources[id.value - 1];
        OBLO_ASSERT(resource.stableId);

        auto& stableBuffer = m_stableBuffers.at(stable_buffer_key{
            .stableId = resource.stableId,
            .usage = resource.usage,
            .size = resource.size,
        });

        stableBuffer.previousStages = stages;
        stableBuffer.previousAccess = access;
        stableBuffer.previousAccessKind = accessKind;
    }

    void resource_pool::destroy_pool_next_frame(gpu::gpu_instance& ctx)
    {
        if (m_currentFramePool)
        {
            // Queued via gpu_instance::flush_deferred_disposal and destroyed once the frame's submit completes.
            ctx.destroy_next_frame(m_currentFramePool);
            m_currentFramePool = {};
            m_currentFramePoolDescriptors.clear();
            m_currentFramePoolImages.clear();
        }
    }

    void resource_pool::create_textures(gpu::gpu_instance& gpu)
    {
        dynamic_array<gpu::image_descriptor> descriptors;
        descriptors.reserve(m_textureResources.size());

        // For now we just allocate all textures
        for (auto& textureResource : m_textureResources)
        {
            if (textureResource.stableId)
            {
                acquire_from_pool(gpu, textureResource);
                OBLO_ASSERT(textureResource.handle);
                continue;
            }

            if (textureResource.isExternal)
            {
                continue;
            }

            descriptors.emplace_back(textureResource.descriptor);
        }

        if (descriptors.empty())
        {
            destroy_pool_next_frame(gpu);
            return;
        }

        // If nothing changed, reuse the images from last frame
        bool canReusePool = m_currentFramePool && descriptors.size() == m_currentFramePoolDescriptors.size();

        if (canReusePool)
        {
            for (usize i = 0; i < descriptors.size(); ++i)
            {
                if (!struct_compare<equal_to>(descriptors[i], m_currentFramePoolDescriptors[i]))
                {
                    canReusePool = false;
                    break;
                }
            }
        }

        if (!canReusePool)
        {
            destroy_pool_next_frame(gpu);

            dynamic_array<h32<gpu::image>> images;
            images.resize_default(descriptors.size());

            const expected pool = gpu.create_image_pool(descriptors, images);

            if (!pool)
            {
                OBLO_ASSERT(pool);
                return;
            }

            m_currentFramePool = *pool;
            m_currentFramePoolDescriptors = std::move(descriptors);
            m_currentFramePoolImages = std::move(images);
        }

        for (usize imageIdx = 0, textureIdx = 0;
            imageIdx < m_currentFramePoolImages.size() && textureIdx < m_textureResources.size();
            ++textureIdx)
        {
            auto& textureResource = m_textureResources[textureIdx];

            if (textureResource.stableId || textureResource.isExternal)
            {
                OBLO_ASSERT(textureResource.handle);
                continue;
            }

            textureResource.handle = m_currentFramePoolImages[imageIdx];
            ++imageIdx;

            OBLO_ASSERT(textureResource.handle);
        }
    }

    void resource_pool::create_buffers(gpu::gpu_instance& ctx)
    {
        for (auto& buffer : m_bufferResources)
        {
            if (buffer.isExternal)
            {
                OBLO_ASSERT(buffer.buffer);
                continue;
            }

            if (buffer.stableId)
            {
                acquire_from_pool(ctx, buffer);
                continue;
            }

            monotonic_gpu_buffer* poolBuffer{};

            for (auto& pool : m_bufferPools)
            {
                if (pool.usage.contains_all(buffer.usage))
                {
                    poolBuffer = &pool.buffer;
                    break;
                }
            }

            OBLO_ASSERT(poolBuffer, "Couldn't find compatible pool");

            const auto r = poolBuffer->allocate(ctx, buffer.size);

            if (r)
            {
                buffer.buffer = r->buffer;
                buffer.offset = r->offset;
                buffer.size = r->size;
            }
        }
    }

    bool resource_pool::stable_texture_key::operator==(const stable_texture_key& rhs) const
    {
        return stableId == rhs.stableId && struct_compare<equal_to>(descriptor, rhs.descriptor);
    }

    usize resource_pool::stable_texture_key_hash::operator()(const stable_texture_key& key) const
    {
        return struct_hash<std::hash>(key);
    }

    usize resource_pool::stable_buffer_key_hash::operator()(const stable_buffer_key& key) const
    {
        return struct_hash<std::hash>(key);
    }

    void resource_pool::acquire_from_pool(gpu::gpu_instance& ctx, texture_resource& resource)
    {
        OBLO_ASSERT(resource.stableId);

        const auto [it, isNew] =
            m_stableTextures.try_emplace(stable_texture_key{resource.stableId, resource.descriptor});

        if (isNew)
        {
            const expected newImage = ctx.create_image(resource.descriptor);
            newImage.assert_value();

            it->second.allocatedImage = *newImage;
            it->second.creationTime = m_frame;
        }

        resource.framesAlive = m_frame - it->second.creationTime;
        resource.handle = it->second.allocatedImage;

        it->second.lastUsedTime = m_frame;
    }

    void resource_pool::acquire_from_pool(gpu::gpu_instance& ctx, buffer_resource& resource)
    {
        OBLO_ASSERT(resource.stableId);
        const auto [it, isNew] = m_stableBuffers.try_emplace(stable_buffer_key{
            .stableId = resource.stableId,
            .usage = resource.usage,
            .size = resource.size,
        });

        if (isNew)
        {
            const expected newBuffer = ctx.create_buffer({
                .size = resource.size,
                .memoryProperties = {gpu::memory_usage::gpu_only},
                .usages = resource.usage,
            });

            // TODO: Should propagate the errors somehow maybe
            it->second.allocatedBuffer = newBuffer.assert_value_or({});
            it->second.creationTime = m_frame;
        }

        resource.buffer = it->second.allocatedBuffer;
        resource.offset = 0;
        resource.framesAlive = m_frame - it->second.creationTime;

        it->second.lastUsedTime = m_frame;
    }

    void resource_pool::free_stable_textures(gpu::gpu_instance& ctx, u32 unusedFor)
    {
        for (auto it = m_stableTextures.begin(); it != m_stableTextures.end();)
        {
            const auto dt = m_frame - it->second.lastUsedTime;

            if (dt < unusedFor)
            {
                ++it;
            }
            else
            {
                ctx.destroy_next_frame(it->second.allocatedImage);
                it = m_stableTextures.erase(it);
            }
        }
    }

    void resource_pool::free_stable_buffers(gpu::gpu_instance& ctx, u32 unusedFor)
    {
        for (auto it = m_stableBuffers.begin(); it != m_stableBuffers.end();)
        {
            const auto dt = m_frame - it->second.lastUsedTime;

            if (dt < unusedFor)
            {
                ++it;
            }
            else
            {
                ctx.destroy_next_frame(it->second.allocatedBuffer);
                it = m_stableBuffers.erase(it);
            }
        }
    }
}