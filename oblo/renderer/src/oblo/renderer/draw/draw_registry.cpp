#include <oblo/renderer/draw/draw_registry.hpp>

#include <oblo/core/allocation_helpers.hpp>
#include <oblo/core/array_size.hpp>
#include <oblo/core/buffered_array.hpp>
#include <oblo/core/data_format.hpp>
#include <oblo/core/flags.hpp>
#include <oblo/core/frame_allocator.hpp>
#include <oblo/core/iterator/zip_range.hpp>
#include <oblo/core/span.hpp>
#include <oblo/core/string/string.hpp>
#include <oblo/core/string/string_interner.hpp>
#include <oblo/ecs/archetype_storage.hpp>
#include <oblo/ecs/component_type_desc.hpp>
#include <oblo/ecs/range.hpp>
#include <oblo/ecs/type_set.hpp>
#include <oblo/ecs/utility/deferred.hpp>
#include <oblo/ecs/utility/registration.hpp>
#include <oblo/gpu/gpu_instance.hpp>
#include <oblo/gpu/staging_buffer.hpp>
#include <oblo/log/log.hpp>
#include <oblo/renderer/data/components.hpp>
#include <oblo/renderer/data/gpu_aabb.hpp>
#include <oblo/renderer/data/tags_internal.hpp>
#include <oblo/renderer/draw/dynamic_buffer.hpp>
#include <oblo/renderer/draw/instance_data_type_registry.hpp>
#include <oblo/renderer/draw/mesh_table.hpp>
#include <oblo/renderer/draw/monotonic_gbu_buffer.hpp>
#include <oblo/resource/resource_ptr.hpp>
#include <oblo/resource/resource_ref.hpp>
#include <oblo/resource/resource_registry.hpp>
#include <oblo/scene/components/global_transform_component.hpp>
#include <oblo/scene/resources/mesh.hpp>
#include <oblo/trace/profile.hpp>

#include <array>
#include <charconv>

namespace oblo
{
    struct alpha_masked_tag;

    namespace
    {
        // TODO: Remove the limitation, instead allocate 1 buffer and sub-allocate it with fixed size batches
        constexpr u32 MaxVerticesPerBatch{1u << 24};
        constexpr u32 MaxIndicesPerBatch{1u << 28};
        constexpr u32 MaxMeshesPerBatch{1u << 14};
        constexpr u32 MaxMeshletsPerBatch{1u << 20};

        constexpr u32 MaxAttributesCount{u32(attribute_kind::enum_max)};
        using buffer_columns = std::array<buffer_table_column_description, MaxAttributesCount>;

        enum class vertex_attributes : u8
        {
            position,
            normal,
            tangent,
            bitangent,
            uv0,
            joint_indices,
            joint_weights,
            enum_max,
        };

        enum class mesh_data_buffers : u8
        {
            mesh_draw_range,
            aabb,
            full_index_buffer,
        };

        constexpr vertex_attributes convert_vertex_attribute(attribute_kind attribute)
        {
            switch (attribute)
            {
            case attribute_kind::position:
                return vertex_attributes::position;
            case attribute_kind::normal:
                return vertex_attributes::normal;
            case attribute_kind::uv0:
                return vertex_attributes::uv0;
            case attribute_kind::tangent:
                return vertex_attributes::tangent;
            case attribute_kind::bitangent:
                return vertex_attributes::bitangent;
            case attribute_kind::joint_indices:
                return vertex_attributes::joint_indices;
            case attribute_kind::joint_weights:
                return vertex_attributes::joint_weights;
            default:
                unreachable();
            }
        }

        constexpr h32<draw_mesh> make_mesh_id(const mesh_handle m)
        {
            return std::bit_cast<h32<draw_mesh>>(m);
        }

        struct mesh_draw_range
        {
            u32 vertexOffset;
            u32 indexOffset;
            u32 meshletOffset;
            u32 meshletCount;
        };

        struct gpu_full_index_buffer
        {
            h64<gpu::device_address> deviceAddress;
            u32 indexType;
            u32 _padding;
        };

        // Global id containing instance table and instance index, this is the same id that we store in the visibility
        // buffer and as instanceCustomIndex in the acceleration structures for ray-tracing.
        draw_instance_id_component make_global_instance_id(u32 instanceTableId, u32 instanceIndex)
        {
            [[maybe_unused]] constexpr u32 totalBits = 24;
            constexpr u32 instanceIndexBits = 20;
            constexpr u32 mask = (1u << instanceIndexBits) - 1;

            OBLO_ASSERT(instanceTableId < (1u << (totalBits - instanceIndexBits)));
            OBLO_ASSERT(instanceIndex <= mask);

            return {(instanceIndex & mask) | (instanceTableId << instanceIndexBits)};
        }
    }

    struct draw_registry::rt_data
    {
        struct blas_build_info
        {
            span<gpu::acceleration_structure_geometry_descriptor> geometry;
            span<gpu::acceleration_structure_build_range> ranges;
            h32<gpu::acceleration_structure> accelerationStructure{};
            u64 scratchSize{};
        };

        dynamic_buffer scratchBuffer;
        dynamic_buffer instanceBuffer;

        h32<gpu::acceleration_structure> tlas{};

        // Per-frame prepared build data (valid between prepare_raytracing_structures and build_raytracing_structures)
        dynamic_array<gpu::acceleration_structure_instance> pendingInstances;
        dynamic_array<blas_build_info> pendingBlasBuilds;
        u64 pendingBlasScratchSize{};
        usize firstBlasUpload{};
    };

    struct draw_registry::blas
    {
        h32<gpu::acceleration_structure> as{};
        resource_ref<mesh> mesh;
        h32<gpu::buffer> fullIndexBuffer;
    };

    struct draw_registry::pending_mesh_upload
    {
        gpu::staging_buffer_span src;
        gpu::buffer_range dst;
    };

    struct draw_registry::instance_data_type_info
    {
        u32 gpuInstanceBufferId;
    };

    draw_registry::draw_registry() = default;

    draw_registry::~draw_registry()
    {
        shutdown();
    }

    void draw_registry::init(gpu::gpu_instance& ctx,
        gpu::staging_buffer& stagingBuffer,
        string_interner& interner,
        ecs::entity_registry& entities,
        const resource_registry& resourceRegistry,
        const instance_data_type_registry& instanceDataTypeRegistry)
    {
        m_ctx = &ctx;
        m_stagingBuffer = &stagingBuffer;
        m_entities = &entities;
        m_typeRegistry = &m_entities->get_type_registry();
        m_resourceRegistry = &resourceRegistry;
        m_rt = allocate_unique<rt_data>();

        mesh_attribute_description attributes[u32(vertex_attributes::enum_max)]{};

        attributes[u32(vertex_attributes::position)] = {
            .name = interner.get_or_add("in_Position"_hsv).rebind<buffer_table_name>(),
            .elementSize = sizeof(f32) * 3,
        };

        attributes[u32(vertex_attributes::normal)] = {
            .name = interner.get_or_add("in_Normal"_hsv).rebind<buffer_table_name>(),
            .elementSize = sizeof(f32) * 3,
        };

        attributes[u32(vertex_attributes::tangent)] = {
            .name = interner.get_or_add("in_Tangent"_hsv).rebind<buffer_table_name>(),
            .elementSize = sizeof(f32) * 3,
        };

        attributes[u32(vertex_attributes::bitangent)] = {
            .name = interner.get_or_add("in_Bitangent"_hsv).rebind<buffer_table_name>(),
            .elementSize = sizeof(f32) * 3,
        };

        attributes[u32(vertex_attributes::uv0)] = {
            .name = interner.get_or_add("in_UV0"_hsv).rebind<buffer_table_name>(),
            .elementSize = sizeof(f32) * 2,
        };

        attributes[u32(vertex_attributes::joint_indices)] = {
            .name = interner.get_or_add("in_JointIndices"_hsv).rebind<buffer_table_name>(),
            .elementSize = sizeof(u16) * 4,
        };

        attributes[u32(vertex_attributes::joint_weights)] = {
            .name = interner.get_or_add("in_JointWeights"_hsv).rebind<buffer_table_name>(),
            .elementSize = sizeof(f32) * 4,
        };

        OBLO_ASSERT(
            [&attributes]
            {
                for (auto& a : attributes)
                {
                    if (!a.name)
                    {
                        return false;
                    }
                }

                return true;
            }());

        const mesh_attribute_description meshData[] = {
            {
                .name = interner.get_or_add("b_meshDrawRange"_hsv).rebind<buffer_table_name>(),
                .elementSize = sizeof(mesh_draw_range),
            },
            {
                .name = interner.get_or_add("b_MeshAABBs"_hsv).rebind<buffer_table_name>(),
                .elementSize = sizeof(gpu_aabb),
            },
            {
                .name = interner.get_or_add("b_FullIndexBuffer"_hsv).rebind<buffer_table_name>(),
                .elementSize = sizeof(gpu_full_index_buffer),
            },
        };

        static_assert(array_size(meshData) == MeshBuffersCount);

        for (usize i = 0; i < MeshBuffersCount; ++i)
        {
            m_meshDataNames[i] = meshData[i].name;
        }

        constexpr flags commonBufferUsages = gpu::buffer_usage::transfer_destination |
            gpu::buffer_usage::device_address | gpu::buffer_usage::acceleration_structure_build_input;

        [[maybe_unused]] const auto meshDbInit = m_meshes.init({
            .gpu = *m_ctx,
            .attributes = attributes,
            .meshData = meshData,
            .vertexBufferUsage = commonBufferUsages | gpu::buffer_usage::storage,
            .indexBufferUsage = commonBufferUsages | gpu::buffer_usage::index,
            .meshBufferUsage = commonBufferUsages | gpu::buffer_usage::storage,
            .tableVertexCount = MaxVerticesPerBatch,
            .tableIndexCount = MaxIndicesPerBatch,
            .tableMeshCount = MaxMeshesPerBatch,
            .tableMeshletCount = MaxMeshletsPerBatch,
        });

        OBLO_ASSERT(meshDbInit);

        const gpu::device_info& deviceInfo = ctx.get_device_info();
        m_rtScratchBufferAlignment = deviceInfo.minAccelerationStructureScratchOffsetAlignment;

        m_rt->scratchBuffer.init(*m_ctx,
            gpu::buffer_usage::storage | gpu::buffer_usage::device_address,
            {flags{gpu::memory_requirement::device_local}},
            m_rtScratchBufferAlignment);

        m_rt->instanceBuffer.init(*m_ctx,
            gpu::buffer_usage::acceleration_structure_build_input | gpu::buffer_usage::device_address |
                gpu::buffer_usage::transfer_destination,
            {flags{gpu::memory_requirement::device_local}},
            0);

        for (const auto& [type, info] : instanceDataTypeRegistry)
        {
            const auto componentType = m_typeRegistry->find_component(type);

            if (!componentType)
            {
                log::error("Failed to find component type for instance data type {}", type.name);
                OBLO_ASSERT(componentType);
                continue;
            }

            m_instanceDataTypeNames.emplace(componentType, info.gpuBufferId);
            m_instanceDataTypes.add(componentType);
        }

        m_instanceComponent = m_typeRegistry->find_component<draw_instance_component>();
        m_instanceIdComponent = m_typeRegistry->find_component<draw_instance_id_component>();
        m_indexNoneTag = m_typeRegistry->find_tag<mesh_index_none_tag>();
        m_indexU8Tag = m_typeRegistry->find_tag<mesh_index_u8_tag>();
        m_indexU16Tag = m_typeRegistry->find_tag<mesh_index_u16_tag>();
        m_indexU32Tag = m_typeRegistry->find_tag<mesh_index_u32_tag>();
        m_alphaMaskedTag = m_typeRegistry->find_tag<alpha_masked_tag>();

        OBLO_ASSERT(m_instanceComponent);
        OBLO_ASSERT(m_instanceIdComponent);

        OBLO_ASSERT(m_indexNoneTag);
        OBLO_ASSERT(m_indexU8Tag);
        OBLO_ASSERT(m_indexU16Tag);
        OBLO_ASSERT(m_indexU32Tag);
    }

    void draw_registry::shutdown()
    {
        if (!m_ctx || !m_rt)
        {
            return;
        }

        m_ctx->wait_idle().assert_value();

        m_meshes.shutdown();
        m_rt->scratchBuffer.shutdown();
        m_rt->instanceBuffer.shutdown();

        for (auto& blas : m_meshToBlas.values())
        {
            if (blas.as)
            {
                m_ctx->destroy(blas.as);
                blas.as = {};
            }

            if (blas.fullIndexBuffer)
            {
                m_ctx->destroy(blas.fullIndexBuffer);
                blas.fullIndexBuffer = {};
            }
        }

        m_meshToBlas.clear();

        if (m_rt->tlas)
        {
            m_ctx->destroy(m_rt->tlas);
            m_rt->tlas = {};
        }

        m_rt.reset();
        m_ctx = nullptr;
    }

    h32<draw_mesh> draw_registry::try_get_mesh(const resource_ref<mesh>& resourceId) const
    {
        if (const auto it = m_cachedMeshes.find(resourceId.id); it != m_cachedMeshes.end())
        {
            return it->second;
        }

        return {};
    }

    h32<draw_mesh> draw_registry::get_or_create_mesh(const resource_ref<mesh>& resourceId)
    {
        if (const auto it = m_cachedMeshes.find(resourceId.id); it != m_cachedMeshes.end())
        {
            return it->second;
        }

        const auto anyResource = m_resourceRegistry->get_resource(resourceId.id);
        const auto meshResource = anyResource.as<mesh>();

        if (!meshResource)
        {
            return {};
        }

        // TODO: Let it load asynchronously instead of blocking
        meshResource.load_sync();

        mesh convertedMesh;

        const mesh* const meshPtr = meshResource.get();

        const u32 numAttributes = meshPtr->get_attributes_count();

        u32 vertexAttributesCount{0};

        auto indexType = gpu::mesh_index_type::none;

        flags<vertex_attributes> attributeFlags;
        attribute_kind meshAttributes[u32(vertex_attributes::enum_max)];
        u32 attributeIds[u32(vertex_attributes::enum_max)];

        for (u32 i = 0; i < numAttributes; ++i)
        {
            const auto& meshAttribute = meshPtr->get_attribute_at(i);

            if (const auto kind = meshAttribute.kind; is_vertex_attribute(kind))
            {
                const vertex_attributes a = convert_vertex_attribute(kind);
                meshAttributes[vertexAttributesCount] = kind;
                attributeIds[vertexAttributesCount] = u32(a);
                attributeFlags |= a;

                ++vertexAttributesCount;
            }
            else if (kind == attribute_kind::microindices)
            {
                switch (meshAttribute.format)
                {
                case data_format::u8:
                    indexType = gpu::mesh_index_type::u8;
                    break;

                default:
                    OBLO_ASSERT(false, "Rasterization only supports u8 micro-indices");
                    break;
                }
            }
        }

        const auto meshHandle = m_meshes.create_mesh(attributeFlags.data(),
            indexType,
            meshPtr->get_vertex_count(),
            meshPtr->get_index_count(),
            meshPtr->get_meshlet_count());

        if (!meshHandle)
        {
            return {};
        }

        gpu::buffer_range indexBuffer{};
        gpu::buffer_range meshletsBuffer{};
        gpu::buffer_range vertexBuffers[u32(vertex_attributes::enum_max)];

        gpu::buffer_range meshDataBuffers[MeshBuffersCount]{};

        [[maybe_unused]] const auto fetchedBuffers = m_meshes.fetch_buffers(meshHandle,
            {attributeIds, vertexAttributesCount},
            {vertexBuffers, vertexAttributesCount},
            &indexBuffer,
            m_meshDataNames,
            meshDataBuffers,
            &meshletsBuffer);

        OBLO_ASSERT(fetchedBuffers);

        if (indexBuffer.buffer)
        {
            const auto data = meshPtr->get_attribute(attribute_kind::microindices);
            defer_upload(data, indexBuffer);
        }

        if (meshletsBuffer.buffer)
        {
            const auto data = meshPtr->get_meshlets();
            defer_upload(as_bytes(data), meshletsBuffer);
        }

        for (u32 i = 0; i < vertexAttributesCount; ++i)
        {
            const auto kind = meshAttributes[i];
            const auto data = meshPtr->get_attribute(kind);

            defer_upload(data, vertexBuffers[i]);
        }

        {
            const auto range = m_meshes.get_table_range(meshHandle);

            const mesh_draw_range drawRange{
                .vertexOffset = range.vertexOffset,
                .indexOffset = range.indexOffset,
                .meshletOffset = range.meshletOffset,
                .meshletCount = range.meshletCount,
            };

            defer_upload(as_bytes(span{&drawRange, 1}), meshDataBuffers[u32(mesh_data_buffers::mesh_draw_range)]);
        }

        {
            const auto aabb = meshPtr->get_aabb();
            const gpu_aabb gpuAabb{.min = aabb.min, .max = aabb.max};
            defer_upload(as_bytes(span{&gpuAabb, 1}), meshDataBuffers[u32(mesh_data_buffers::aabb)]);
        }

        const h32<draw_mesh> globalMeshId{make_mesh_id(meshHandle)};
        m_cachedMeshes.emplace(resourceId.id, globalMeshId);

        // We need to cache the meshlets to build the BLAS on-demand

        const auto [meshIt, ok] = m_meshToBlas.emplace(globalMeshId);
        OBLO_ASSERT(ok);

        meshIt->mesh = resourceId;

        return globalMeshId;
    }

    void draw_registry::create_instances()
    {
        ecs::deferred deferred;

        for (auto&& chunk : m_entities->range<const draw_mesh_component>().exclude<draw_instance_component>())
        {
            for (const auto [entity, mesh] : chunk.zip<ecs::entity, const draw_mesh_component>())
            {
                const auto meshHandle = mesh.mesh;

                if (!meshHandle)
                {
                    continue;
                }

                ecs::component_and_tag_sets sets{};

                // We add tags for different index types, because we won't be able to draw these meshes together
                switch (m_meshes.get_index_type({meshHandle.value}))
                {
                case gpu::mesh_index_type::none:
                    sets.tags.add(m_indexNoneTag);
                    break;
                case gpu::mesh_index_type::u8:
                    sets.tags.add(m_indexU8Tag);
                    break;
                case gpu::mesh_index_type::u16:
                    sets.tags.add(m_indexU16Tag);
                    break;
                case gpu::mesh_index_type::u32:
                    sets.tags.add(m_indexU32Tag);
                    break;
                default:
                    unreachable();
                }

                sets.components.add(m_instanceComponent);
                sets.components.add(m_instanceIdComponent);

                deferred.add(entity, sets);

                // This is not a real add, the component was added in the erased version
                auto& instance = deferred.add<draw_instance_component>(entity);
                instance.mesh = mesh_handle{meshHandle.value};
            }
        }

        deferred.apply(*m_entities);
    }

    void draw_registry::defer_upload(const span<const byte> data, const gpu::buffer_range& b)
    {
        OBLO_ASSERT(b.size == data.size());

        // Do we need info on pipeline barriers?
        [[maybe_unused]] const auto result = m_stagingBuffer->stage(data);

        OBLO_ASSERT(result,
            "We need to flush uploads every now and then instead, or let staging buffer take care of it");

        m_pendingMeshUploads.emplace_back(*result, b);
    }

    void draw_registry::flush_uploads(hptr<gpu::command_buffer> commandBuffer)
    {
        if (!m_pendingMeshUploads.empty())
        {
            const gpu::global_memory_barrier before[] = {
                {
                    .previousPipelines = gpu::pipeline_sync_stage::all_commands,
                    .previousAccesses = gpu::memory_access_type::any_read | gpu::memory_access_type::any_write,
                    .nextPipelines = gpu::pipeline_sync_stage::transfer,
                    .nextAccesses = gpu::memory_access_type::any_write,
                },
            };

            m_ctx->cmd_label_begin(commandBuffer, "draw_registry::flush_uploads");
            m_ctx->cmd_apply_barriers(commandBuffer, {.memory = before});

            for (const auto& upload : m_pendingMeshUploads)
            {
                m_stagingBuffer->upload(commandBuffer, upload.src, upload.dst.buffer, upload.dst.offset);
            }

            const gpu::global_memory_barrier after[] = {
                {
                    .previousPipelines = gpu::pipeline_sync_stage::transfer,
                    .previousAccesses = gpu::memory_access_type::any_write,
                    .nextPipelines = gpu::pipeline_sync_stage::all_commands,
                    .nextAccesses = gpu::memory_access_type::any_read,
                },
            };

            m_ctx->cmd_apply_barriers(commandBuffer, {.memory = after});
            m_ctx->cmd_label_end(commandBuffer);

            m_pendingMeshUploads.clear();
        }
    }

    void draw_registry::generate_mesh_database(frame_allocator& allocator)
    {
        m_meshDatabaseData = m_meshes.create_mesh_table_lookup(allocator);
    }

    void draw_registry::generate_draw_calls(frame_allocator& allocator)
    {
        create_instances();

        const span archetypes = m_entities->get_archetypes();

        if (archetypes.empty())
        {
            return;
        }

        batch_draw_data* const frameDrawData = allocate_n<batch_draw_data>(allocator, archetypes.size());

        // We will move this forward again on the first iteration
        batch_draw_data* currentDrawBatch = frameDrawData - 1;
        u32 drawBatches{};

        for (const auto archetype : archetypes)
        {
            const ecs::component_and_tag_sets typeSets = ecs::get_component_and_tag_sets(archetype);

            const bool isDrawBatch = typeSets.components.contains(m_instanceComponent);

            // We filter which archetypes to upload to GPU. Anything that we might want to access in the shader as
            // instance data should be included here.
            if (!isDrawBatch && typeSets.components.intersection(m_instanceDataTypes).is_empty())
            {
                continue;
            }

            const u32 numEntities = ecs::get_entities_count(archetype);

            if (numEntities == 0)
            {
                continue;
            }

            const span componentTypes = ecs::get_component_types(archetype);

            ++currentDrawBatch;

            *currentDrawBatch = {
                .instanceTableId = drawBatches,
            };

            ++drawBatches;

            // TODO: Don't blindly update all instance buffers every frame
            // Update instance buffers

            const auto allComponentsCount = componentTypes.size();

            draw_instance_buffers instanceBuffers{
                .instanceBufferIds = allocate_n<u32>(allocator, allComponentsCount),
                .buffersData = allocate_n<gpu::staging_buffer_span>(allocator, allComponentsCount),
                .count = 0u,
            };

            const auto dataOffsets = allocate_n_span<u32>(allocator, allComponentsCount);
            const auto componentData = allocate_n_span<std::byte*>(allocator, allComponentsCount);

            for (usize i = 0; i < allComponentsCount; ++i)
            {
                const auto componentType = componentTypes[i];

                if (!m_instanceDataTypes.contains(componentType))
                {
                    continue;
                }

                const auto& typeDesc = m_typeRegistry->get_component_type_desc(componentType);
                const u32 bufferSize = typeDesc.size * numEntities;

                const expected allocation = m_stagingBuffer->stage_allocate(bufferSize);
                OBLO_ASSERT(allocation);

                auto* const typeInfo = m_instanceDataTypeNames.try_find(componentType);

                instanceBuffers.buffersData[instanceBuffers.count] = *allocation;
                instanceBuffers.instanceBufferIds[instanceBuffers.count] =
                    typeInfo ? typeInfo->gpuInstanceBufferId : ~u32{};

                ++instanceBuffers.count;
            }

            u32 numProcessedEntities{0};

            ecs::for_each_chunk(archetype,
                componentTypes,
                dataOffsets,
                componentData,
                [&](const ecs::entity*, span<std::byte*> componentArrays, u32 numEntitiesInChunk)
                {
                    for (usize i = 0, j = 0; i < allComponentsCount; ++i)
                    {
                        if (componentTypes[i] == m_instanceIdComponent)
                        {
                            auto* const instanceIds =
                                start_lifetime_as_array<draw_instance_id_component>(componentArrays[i],
                                    numEntitiesInChunk);

                            const auto instanceTableId = currentDrawBatch->instanceTableId;

                            for (u32 e = 0; e < numEntitiesInChunk; ++e)
                            {
                                const auto instanceIndex = e + numProcessedEntities;
                                instanceIds[e] = make_global_instance_id(instanceTableId, instanceIndex);
                            }

                            continue;
                        }
                        else if (!m_instanceDataTypes.contains(componentTypes[i]))
                        {
                            continue;
                        }

                        const auto& typeDesc = m_typeRegistry->get_component_type_desc(componentTypes[i]);

                        const u32 chunkSize = typeDesc.size * numEntitiesInChunk;
                        const u32 dstOffset = typeDesc.size * numProcessedEntities;

                        const auto& instanceBuffer = instanceBuffers.buffersData[j];

                        m_stagingBuffer->copy_to(instanceBuffer, dstOffset, {componentArrays[i], chunkSize});

                        ++j;
                    }

                    numProcessedEntities += numEntitiesInChunk;
                });

            currentDrawBatch->instanceBuffers = instanceBuffers;
            currentDrawBatch->numInstances = numProcessedEntities;
            currentDrawBatch->kind = isDrawBatch ? batch_kind::draw : batch_kind::instance_data;
            currentDrawBatch->componentsAndTags = ecs::get_component_and_tag_sets(archetype);
        }

        m_drawData = frameDrawData;
        m_drawDataCount = drawBatches;
    }

    void draw_registry::prepare_raytracing_structures(frame_allocator& allocator)
    {
        OBLO_PROFILE_SCOPE();

        const auto entityRange =
            m_entities->range<draw_mesh_component, draw_instance_id_component, global_transform_component>()
                .with<draw_raytraced_tag>();

        auto& instances = m_rt->pendingInstances;
        instances.clear();
        instances.reserve(4096);

        auto& blasBuilds = m_rt->pendingBlasBuilds;
        blasBuilds.clear();
        blasBuilds.reserve(256);

        m_rt->pendingBlasScratchSize = 0;
        m_rt->firstBlasUpload = m_pendingMeshUploads.size();

        for (auto&& chunk : entityRange)
        {
            for (const auto&& [entity, mesh, drawInstanceId, transform] : chunk.zip<const ecs::entity,
                     const draw_mesh_component,
                     const draw_instance_id_component,
                     const global_transform_component>())
            {
                const bool isAlphaMasked =
                    m_alphaMaskedTag && m_entities->get_component_and_tag_sets(entity).tags.contains(m_alphaMaskedTag);
                auto* const blas = m_meshToBlas.try_find(mesh.mesh);

                if (!blas)
                {
                    continue;
                }

                if (!blas->as)
                {
                    const auto meshPtr = m_resourceRegistry->get_resource(blas->mesh.id).as<oblo::mesh>();

                    if (!meshPtr)
                    {
                        continue;
                    }

                    const u32 positionAttribute[] = {u32(vertex_attributes::position)};
                    gpu::buffer_range positionBuffer[1];

                    const mesh_handle meshHandle = std::bit_cast<mesh_handle>(mesh.mesh);

                    if (!m_meshes
                            .fetch_buffers(meshHandle, positionAttribute, positionBuffer, nullptr, {}, {}, nullptr))
                    {
                        continue;
                    }

                    // TODO: We need a better solution, we can't use the microindices (mostly because of no support of
                    // building the BLAS from u8 indices)
                    h32<gpu::buffer> allocatedIndexBuffer{};

                    const auto indexType = meshPtr->get_attribute_format(attribute_kind::indices);
                    const auto indexData = meshPtr->get_attribute(attribute_kind::indices);

                    gpu::mesh_index_type meshIndexType{};

                    switch (indexType)
                    {
                    case data_format::u16:
                        meshIndexType = gpu::mesh_index_type::u16;
                        break;
                    case data_format::u32:
                        meshIndexType = gpu::mesh_index_type::u32;
                        break;
                    default:
                        OBLO_ASSERT(false, "Ray-Tracing only supports u16 and u32 indices");
                        continue;
                    }

                    const auto indexBufferByteSize = narrow_cast<u32>(indexData.size_bytes());

                    allocatedIndexBuffer =
                        m_ctx
                            ->create_buffer({
                                .size = indexBufferByteSize,
                                .usages = gpu::buffer_usage::transfer_destination | gpu::buffer_usage::index |
                                    gpu::buffer_usage::storage | gpu::buffer_usage::device_address |
                                    gpu::buffer_usage::acceleration_structure_build_input,
                            })
                            .assert_value_or({});

                    if (!allocatedIndexBuffer)
                    {
                        continue;
                    }

                    const gpu::buffer_range indexBuffer{
                        .buffer = allocatedIndexBuffer,
                        .size = indexBufferByteSize,
                    };

                    const h64 indexAddress = m_ctx->get_device_address(allocatedIndexBuffer);

                    const auto geometry =
                        allocate_n_span<gpu::acceleration_structure_geometry_descriptor>(allocator, 1u);
                    const auto ranges = allocate_n_span<gpu::acceleration_structure_build_range>(allocator, 1u);
                    const u32 maxPrimitives[1] = {meshPtr->get_index_count() / 3};

                    geometry[0] = {
                        .kind = gpu::acceleration_structure_geometry_kind::triangles,
                        .flags = gpu::acceleration_structure_geometry_flag::opaque,
                        .triangles =
                            {
                                .vertexFormat = gpu::data_format::r32g32b32_sfloat,
                                .vertexBuffer = positionBuffer[0],
                                .vertexStride = sizeof(vec3),
                                .maxVertex = meshPtr->get_vertex_count() - 1,
                                .indexType = meshIndexType,
                                .indexBuffer = indexBuffer,
                            },
                    };

                    ranges[0] = {
                        .primitiveCount = maxPrimitives[0],
                    };

                    const gpu::acceleration_structure_build_sizes sizeInfo =
                        m_ctx->get_acceleration_structure_build_sizes({
                            .type = gpu::acceleration_structure_type::bottom_level,
                            .flags = {},
                            .geometries = geometry,
                            .maxPrimitiveCounts = maxPrimitives,
                        });

                    const expected<h32<gpu::acceleration_structure>, gpu::error> createdBlas =
                        m_ctx->create_acceleration_structure({
                            .type = gpu::acceleration_structure_type::bottom_level,
                            .size = sizeInfo.accelerationStructureSize,
                        });

                    if (!createdBlas)
                    {
                        log::error("Failed to create blas for mesh {}", mesh.mesh.value);

                        // Free the index buffer we allocated as well
                        m_ctx->destroy_next_frame(allocatedIndexBuffer);

                        continue;
                    }

                    blas->as = *createdBlas;
                    blas->fullIndexBuffer = allocatedIndexBuffer;

                    auto& blasBuild = blasBuilds.emplace_back();

                    blasBuild.geometry = geometry;
                    blasBuild.ranges = ranges;
                    blasBuild.accelerationStructure = blas->as;
                    blasBuild.scratchSize =
                        round_up_multiple<u64>(sizeInfo.buildScratchSize, m_rtScratchBufferAlignment);

                    m_rt->pendingBlasScratchSize += blasBuild.scratchSize;

                    // Upload the newly created index buffer
                    defer_upload(indexData, indexBuffer);

                    {
                        // Finally we need to update the mesh table with the reference to our index buffer, so we can
                        // access it in the ray-tracing pipeline
                        const h32<buffer_table_name> meshBufferNames[1]{
                            m_meshDataNames[u32(mesh_data_buffers::full_index_buffer)]};

                        gpu::buffer_range meshBuffers[1]{};

                        m_meshes.fetch_buffers(meshHandle, {}, {}, nullptr, meshBufferNames, meshBuffers, nullptr);

                        OBLO_ASSERT(meshBuffers[0].buffer);

                        const gpu_full_index_buffer fullIndexBufferData[1] = {{
                            .deviceAddress = indexAddress,
                            .indexType = u32(meshIndexType),
                        }};

                        defer_upload(as_bytes(span(fullIndexBufferData)), meshBuffers[0]);
                    }
                }

                // Add the instance to the TLAS
                gpu::acceleration_structure_instance& instance = instances.emplace_back();

                for (u32 i = 0; i < 3; ++i)
                {
                    for (u32 j = 0; j < 4; ++j)
                    {
                        instance.transform[i][j] = transform.localToWorld.columns[j][i];
                    }
                }

                instance.customIndex = drawInstanceId.rtInstanceId;
                instance.mask = 0xff;
                instance.shaderBindingTableRecordOffset = 0;
                instance.flags = gpu::acceleration_structure_instance_flag::triangle_facing_cull_disable |
                    (isAlphaMasked ? gpu::acceleration_structure_instance_flag::force_no_opaque
                                   : gpu::acceleration_structure_instance_flag::force_opaque);
                instance.blas = blas->as;
            }
        }

        // Temporarily we just destroy the TLAS every frame and recreate it
        if (m_rt->tlas)
        {
            m_ctx->destroy_next_frame(m_rt->tlas);
            m_rt->tlas = {};
        }

        const usize instanceStride = m_ctx->get_acceleration_structure_instance_size();
        const usize instanceBufferByteSize = instances.size() * instanceStride;

        m_rt->instanceBuffer.resize_discard(max(1u << 14, u32(instanceBufferByteSize)));

        const auto instanceBuffer = m_rt->instanceBuffer.get_buffer();

        const gpu::acceleration_structure_geometry_descriptor tlasGeometry{
            .kind = gpu::acceleration_structure_geometry_kind::instances,
            .flags = gpu::acceleration_structure_geometry_flag::opaque,
            .instances =
                {
                    .instanceBuffer = instanceBuffer,
                },
        };

        const u32 instanceCount = u32(instances.size());

        const gpu::acceleration_structure_build_sizes sizeInfo = m_ctx->get_acceleration_structure_build_sizes({
            .type = gpu::acceleration_structure_type::top_level,
            .flags = gpu::acceleration_structure_build_flag::prefer_fast_trace,
            .geometries = {&tlasGeometry, 1},
            .maxPrimitiveCounts = {&instanceCount, 1},
        });

        m_rt->tlas = m_ctx
                         ->create_acceleration_structure({
                             .type = gpu::acceleration_structure_type::top_level,
                             .size = sizeInfo.accelerationStructureSize,
                         })
                         .assert_value_or({});

        m_rt->scratchBuffer.resize_discard(narrow_cast<u32>(sizeInfo.buildScratchSize));
    }

    void draw_registry::build_raytracing_structures(frame_allocator& allocator,
        hptr<gpu::command_buffer> commandBufferHandle)
    {
        OBLO_PROFILE_SCOPE();

        const auto& blasBuilds = m_rt->pendingBlasBuilds;
        const auto& instances = m_rt->pendingInstances;
        const u64 blasScratchSize = m_rt->pendingBlasScratchSize;
        const usize firstBlasUpload = m_rt->firstBlasUpload;

        // Actually build the queued BLAS
        if (const usize numQueuedBuilds = blasBuilds.size())
        {
            if (firstBlasUpload != m_pendingMeshUploads.size())
            {
                // Flush any index buffer upload (flush_uploads already emits a transfer -> all_commands barrier)
                flush_uploads(commandBufferHandle);
            }

            const auto buildDescriptors =
                allocate_n_span<gpu::acceleration_structure_build_descriptor>(allocator, numQueuedBuilds);

            const expected scratchBuffer = m_ctx->create_buffer({
                .size = narrow_cast<u32>(blasScratchSize),
                .alignment = m_rtScratchBufferAlignment,
                .memoryProperties = {gpu::memory_usage::gpu_only},
                .usages = gpu::buffer_usage::storage | gpu::buffer_usage::device_address,
            });

            // TODO: Pretty hard to handle the error correctly at this point
            scratchBuffer.assert_value();

            m_ctx->destroy_next_frame(*scratchBuffer);

            u64 scratchOffset = 0;

            for (usize i = 0; i < numQueuedBuilds; ++i)
            {
                const auto& blasBuild = blasBuilds[i];

                buildDescriptors[i] = {
                    .type = gpu::acceleration_structure_type::bottom_level,
                    .flags = {},
                    .mode = gpu::acceleration_structure_build_mode::build,
                    .dstAccelerationStructure = blasBuild.accelerationStructure,
                    .geometries = blasBuild.geometry,
                    .ranges = blasBuild.ranges,
                    .scratchBuffer =
                        {
                            .buffer = *scratchBuffer,
                            .offset = scratchOffset,
                            .size = blasBuild.scratchSize,
                        },
                };

                scratchOffset += blasBuild.scratchSize;
            }

            m_ctx->cmd_label_begin(commandBufferHandle, "Build BLAS");
            const auto blasProfile = m_ctx->cmd_profile_begin(commandBufferHandle, "Build BLAS");
            m_ctx->cmd_build_acceleration_structures(commandBufferHandle, buildDescriptors);
            if (blasProfile)
            {
                m_ctx->cmd_profile_end(commandBufferHandle, *blasProfile);
            }
            m_ctx->cmd_label_end(commandBufferHandle);

            // Add a barrier between BLAS and TLAS construction
            const gpu::global_memory_barrier tlasBarrier{
                .previousPipelines = gpu::pipeline_sync_stage::acceleration_structure_build,
                .previousAccesses = gpu::memory_access_type::any_write,
                .nextPipelines = gpu::pipeline_sync_stage::acceleration_structure_build,
                .nextAccesses = gpu::memory_access_type::any_read,
            };

            m_ctx->cmd_apply_barriers(commandBufferHandle, {.memory = {&tlasBarrier, 1}});
        }

        // Finally build the TLAS
        const usize instanceStride = m_ctx->get_acceleration_structure_instance_size();
        const usize instanceBufferByteSize = instances.size() * instanceStride;
        const auto instanceBuffer = m_rt->instanceBuffer.get_buffer();

        if (!instances.empty())
        {
            const span<byte> encodedInstances = allocate_n_span<byte>(allocator, instanceBufferByteSize);
            m_ctx->write_acceleration_structure_instances(instances, encodedInstances);

            // Upload data using the staging buffer
            const auto staged = m_stagingBuffer->stage(encodedInstances);
            staged.assert_value();

            if (staged)
            {
                const gpu::buffer_memory_barrier before{
                    .bufferRange = instanceBuffer,
                    .previousPipelines = gpu::pipeline_sync_stage::acceleration_structure_build,
                    .previousAccesses = gpu::memory_access_type::any_read,
                    .nextPipelines = gpu::pipeline_sync_stage::transfer,
                    .nextAccesses = gpu::memory_access_type::any_write,
                };

                m_ctx->cmd_apply_barriers(commandBufferHandle, {.buffers = {&before, 1}});

                m_stagingBuffer->upload(commandBufferHandle, *staged, instanceBuffer.buffer, instanceBuffer.offset);

                const gpu::buffer_memory_barrier after{
                    .bufferRange = instanceBuffer,
                    .previousPipelines = gpu::pipeline_sync_stage::transfer,
                    .previousAccesses = gpu::memory_access_type::any_write,
                    .nextPipelines = gpu::pipeline_sync_stage::acceleration_structure_build,
                    .nextAccesses = gpu::memory_access_type::any_read,
                };

                m_ctx->cmd_apply_barriers(commandBufferHandle, {.buffers = {&after, 1}});
            }
        }

        const gpu::acceleration_structure_geometry_descriptor tlasGeometry{
            .kind = gpu::acceleration_structure_geometry_kind::instances,
            .flags = gpu::acceleration_structure_geometry_flag::opaque,
            .instances =
                {
                    .instanceBuffer = instanceBuffer,
                },
        };

        const u32 instanceCount = u32(instances.size());
        const auto tlasScratchBuffer = m_rt->scratchBuffer.get_buffer();

        {
            const gpu::buffer_memory_barrier scratchBarrier{
                .bufferRange = tlasScratchBuffer,
                .previousPipelines = gpu::pipeline_sync_stage::acceleration_structure_build,
                .previousAccesses = gpu::memory_access_type::any_write,
                .nextPipelines = gpu::pipeline_sync_stage::acceleration_structure_build,
                .nextAccesses = gpu::memory_access_type::any_write,
            };

            m_ctx->cmd_apply_barriers(commandBufferHandle, {.buffers = {&scratchBarrier, 1}});
        }

        const gpu::acceleration_structure_build_range tlasRange{
            .primitiveCount = instanceCount,
            .primitiveOffset = 0,
            .firstVertex = 0,
            .transformOffset = 0,
        };

        const gpu::acceleration_structure_build_descriptor tlasBuild{
            .type = gpu::acceleration_structure_type::top_level,
            .flags = gpu::acceleration_structure_build_flag::prefer_fast_trace,
            .mode = gpu::acceleration_structure_build_mode::build,
            .dstAccelerationStructure = m_rt->tlas,
            .geometries = {&tlasGeometry, 1},
            .ranges = {&tlasRange, 1},
            .scratchBuffer = tlasScratchBuffer,
        };

        m_ctx->cmd_label_begin(commandBufferHandle, "Build TLAS");
        const auto tlasProfile = m_ctx->cmd_profile_begin(commandBufferHandle, "Build TLAS");
        m_ctx->cmd_build_acceleration_structures(commandBufferHandle, {&tlasBuild, 1});
        if (tlasProfile)
        {
            m_ctx->cmd_profile_end(commandBufferHandle, *tlasProfile);
        }
        m_ctx->cmd_label_end(commandBufferHandle);

        {
            // Finally add a barrier for using the TLAS in ray tracing pipelines
            const gpu::global_memory_barrier tlasBarrier{
                .previousPipelines = gpu::pipeline_sync_stage::acceleration_structure_build,
                .previousAccesses = gpu::memory_access_type::any_write,
                .nextPipelines = gpu::pipeline_sync_stage::raytracing,
                .nextAccesses = gpu::memory_access_type::any_read,
            };

            m_ctx->cmd_apply_barriers(commandBufferHandle, {.memory = {&tlasBarrier, 1}});
        }

        m_rt->pendingBlasBuilds.clear();
        m_rt->pendingInstances.clear();
        m_rt->pendingBlasScratchSize = 0;
    }

    span<const batch_draw_data> draw_registry::get_draw_calls() const
    {
        return {m_drawData, m_drawDataCount};
    }

    span<const std::byte> draw_registry::get_mesh_database_data() const
    {
        return m_meshDatabaseData;
    }

    h32<gpu::acceleration_structure> draw_registry::get_tlas() const
    {
        return m_rt->tlas;
    }

    ecs::entity_registry& draw_registry::get_entity_registry() const
    {
        return *m_entities;
    }

    usize draw_registry::calculate_mesh_data_size() const
    {
        return m_meshes.calculate_mesh_tables_size();
    }
}