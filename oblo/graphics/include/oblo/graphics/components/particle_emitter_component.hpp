#pragma once

#include <oblo/core/dynamic_array.hpp>
#include <oblo/core/types.hpp>
#include <oblo/nodes/graph_input.hpp>
#include <oblo/particles/particle_resources.hpp>
#include <oblo/reflection/codegen/annotations.hpp>
#include <oblo/resource/resource_ref.hpp>

namespace oblo
{
    /// @brief Spawns and renders a GPU particle system at the entity's transform.
    struct particle_emitter_component
    {
        resource_ref<compiled_particle_system> system;
        bool playing{true};
        bool looping{true};
        f32 duration{5.f};
        f32 spawnRate{50.f};
        bool localSpace{false};
        dynamic_array<graph_input_override> variables;
    } OBLO_COMPONENT("0f65a288-d379-48ce-ad69-da1d5270a38c");
}
