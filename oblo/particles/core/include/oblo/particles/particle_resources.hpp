#pragma once

#include <oblo/core/dynamic_array.hpp>
#include <oblo/core/expected.hpp>
#include <oblo/core/string/cstring_view.hpp>
#include <oblo/core/types.hpp>
#include <oblo/nodes/graph_input.hpp>
#include <oblo/particles/particle_types.hpp>
#include <oblo/reflection/codegen/annotations.hpp>
#include <oblo/resource/resource_ref.hpp>
#include <oblo/resource/resource_traits.hpp>

namespace oblo
{
    struct compiled_shader_blob
    {
        dynamic_array<byte> data;
    } OBLO_RESOURCE();

    struct particle_shader_set
    {
        resource_ref<compiled_shader_blob> spawn;
        resource_ref<compiled_shader_blob> update;
        resource_ref<compiled_shader_blob> renderVert;
        resource_ref<compiled_shader_blob> renderFrag;
    };

    struct compiled_particle_system
    {
        particle_system_desc desc{};
        particle_shader_set vulkanSpirv{};
        dynamic_array<graph_input_desc> variables{};
    } OBLO_RESOURCE();

    inline uuid find_variable_id(const compiled_particle_system& system, string_view name)
    {
        for (const auto& var : system.variables)
        {
            if (var.name.as<string_view>() == name)
            {
                return var.id;
            }
        }
        return {};
    }

    template <>
    struct resource_traits<compiled_shader_blob>
    {
        static constexpr uuid uuid = "d0e083b0-b51e-4449-89d6-a7a46edad3e5"_uuid;
    };

    template <>
    struct resource_traits<compiled_particle_system>
    {
        static constexpr uuid uuid = "3f977a1e-834e-45b7-abbf-495122565ee5"_uuid;
    };

    expected<> save(const compiled_particle_system& system, cstring_view destination);
    expected<> load(compiled_particle_system& system, cstring_view source);

    expected<> load(compiled_shader_blob& blob, cstring_view source);
}
