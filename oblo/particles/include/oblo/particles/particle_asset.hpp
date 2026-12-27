#pragma once

#include <oblo/asset/asset_traits.hpp>
#include <oblo/core/expected.hpp>
#include <oblo/core/string/cstring_view.hpp>
#include <oblo/nodes/node_graph.hpp>
#include <oblo/particles/particle_types.hpp>

namespace oblo
{
    class node_graph_registry;

    struct particle_graph
    {
        static constexpr cstring_view file_extension = ".opgraph";

        node_graph graph;
        particle_system_desc desc{};
    };

    template <>
    struct asset_traits<particle_graph>
    {
        static constexpr uuid uuid = "5022c4ba-64e4-4181-a79e-ae86d5cc8007"_uuid;
    };

    expected<> save(const particle_graph& asset, cstring_view destination);
    expected<> load(particle_graph& asset, const node_graph_registry& registry, cstring_view source);
}
