#include <oblo/core/allocation_helpers.hpp>
#include <oblo/core/deque.hpp>
#include <oblo/core/iterator/deque_chunk_iterator.hpp>
#include <oblo/core/iterator/deque_chunk_range.hpp>
#include <oblo/ecs/entity_registry.hpp>
#include <oblo/ecs/range.hpp>
#include <oblo/renderer/data/components.hpp>
#include <oblo/renderer/graph/node_common.hpp>
#include <oblo/renderer/nodes/providers/ecs_entity_set_provider.hpp>

namespace oblo
{
    namespace
    {
        struct ecs_entity_set_entry
        {
            ecs::entity entity;
            u32 globalInstanceId;
        };
    }

    void ecs_entity_set_provider::build(const frame_graph_build_context& ctx)
    {
        const auto pass = ctx.transfer_pass();
        uploadPass = pass.get();

        ecs::entity_registry& reg = *ctx.access(inRenderWorld).entityRegistry;

        auto& frameAllocator = ctx.get_frame_allocator();

        deque<ecs_entity_set_entry> entities{&frameAllocator,
            deque_config{
                .elementsPerChunk = (1u << 14) / sizeof(ecs_entity_set_entry),
            }};

        // We always keep entity 0, we will store the number of entries in there
        entities.emplace_back();

        for (auto&& chunk : reg.range<const draw_instance_id_component>())
        {
            for (const auto [e, id] : chunk.zip<ecs::entity, draw_instance_id_component>())
            {
                if (id.rtInstanceId == draw_instance_id_component::invalid_id)
                {
                    continue;
                }

                const u32 entityIndex = reg.extract_entity_index(e);

                if (entityIndex >= entities.size())
                {
                    entities.resize(entityIndex + 1);
                }

                entities[entityIndex] = {
                    .entity = e,
                    .globalInstanceId = id.rtInstanceId,
                };
            }
        }

        entities[0].entity.value = u32(entities.size());

        const auto stagedSpans = allocate_n_span<staging_buffer_span>(frameAllocator, entities.chunks_count());
        auto nextStagedSpanIt = stagedSpans.data();

        for (const span chunk : deque_chunk_range(entities))
        {
            const auto stagedSpan = ctx.stage_upload(as_bytes(chunk));
            *nextStagedSpanIt = stagedSpan;
            ++nextStagedSpanIt;
        }

        pass.create(outEntitySet,
            buffer_resource_initializer{
                .size = u32(sizeof(ecs_entity_set_entry) * entities.size()),
            },
            buffer_usage::storage_upload);

        stagedData = stagedSpans;
    }

    void ecs_entity_set_provider::execute(const frame_graph_execute_context& ctx)
    {
        if (!ctx.begin_pass(uploadPass))
        {
            return;
        }

        for (u64 offset = 0, index = 0; index < stagedData.size(); ++index)
        {
            const auto& stagedSpan = stagedData[index];

            ctx.upload(outEntitySet, stagedSpan, offset);

            const auto bytesCount = (stagedSpan.segments[0].end - stagedSpan.segments[0].begin) +
                (stagedSpan.segments[1].end - stagedSpan.segments[1].begin);

            offset += bytesCount;
        }

        ctx.end_pass();
    }
}
