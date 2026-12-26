#pragma once

#include <oblo/core/span.hpp>
#include <oblo/renderer/data/render_world.hpp>
#include <oblo/renderer/graph/enums.hpp>
#include <oblo/renderer/graph/forward.hpp>
#include <oblo/renderer/graph/frame_graph_context.hpp>
#include <oblo/renderer/graph/pins.hpp>

namespace oblo
{
    struct instance_data_table_buffers
    {
        span<pin::buffer> bufferResources;
        const u32* bufferIds;
    };

    using instance_data_table_buffers_span = span<instance_data_table_buffers>;

    struct instance_data_table;

    struct instance_table_node
    {
        pin::buffer outMeshDatabase;
        pin::buffer outInstanceTables;
        pin::data<instance_data_table_buffers_span> outInstanceBuffers;
        pin::data<render_world> inRenderWorld;

        span<instance_data_table> instanceTableArray;

        h32<transfer_pass_instance> uploadPass;

        void build(const frame_graph_build_context& ctx);
        void execute(const frame_graph_execute_context& ctx);
    };

    template <typename PassInstance>
    void acquire_instance_tables(const frame_graph_build_context& ctx,
        const frame_graph_pass_builder<PassInstance>& pass,
        pin::buffer instanceTables,
        pin::data<instance_data_table_buffers_span> instanceBuffers,
        buffer_usage usage)
    {
        pass.acquire(instanceTables, usage);

        for (const auto& instanceBuffer : ctx.access(instanceBuffers))
        {
            for (const auto& r : instanceBuffer.bufferResources)
            {
                pass.acquire(r, usage);
            }
        }
    }
}