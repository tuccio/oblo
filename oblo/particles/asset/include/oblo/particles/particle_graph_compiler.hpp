#pragma once

#include <oblo/core/expected.hpp>
#include <oblo/particles/particle_types.hpp>

namespace oblo
{
    class node_graph;

    class particle_graph_compiler
    {
    public:
        expected<compiled_particle_module> compile(const node_graph& graph) const;
    };
}
