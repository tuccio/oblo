#pragma once

#include <oblo/core/dynamic_array.hpp>
#include <oblo/core/unordered_map.hpp>
#include <oblo/ecs/forward.hpp>
#include <oblo/graphics/services/scene_renderer.hpp>
#include <oblo/math/vec4.hpp>
#include <oblo/particles/particle_emitter_runtime.hpp>
#include <oblo/particles/particle_resources.hpp>
#include <oblo/resource/resource_ptr.hpp>

namespace oblo
{
    class resource_registry;

    class particle_emitter_system
    {
    public:
        void first_update(const ecs::system_update_context& ctx);
        void update(const ecs::system_update_context& ctx);

    private:
        struct emitter_state
        {
            particle_emitter_runtime runtime;
            resource_ptr<compiled_particle_system> system;
            resource_ptr<compiled_shader_blob> spawnBlob;
            resource_ptr<compiled_shader_blob> updateBlob;
            resource_ptr<compiled_shader_blob> vertBlob;
            resource_ptr<compiled_shader_blob> fragBlob;
            dynamic_array<vec4> variables;
        };

    private:
        scene_renderer* m_sceneRenderer{};
        const resource_registry* m_resourceRegistry{};
        unordered_map<u64, emitter_state> m_emitterStates;
        dynamic_array<particle_emitter_extract_data> m_emitters;
    };
}
