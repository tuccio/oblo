#pragma once

#include <oblo/core/dynamic_array.hpp>
#include <oblo/ecs/forward.hpp>
#include <oblo/renderer/data/fog_volume_data.hpp>

namespace oblo::ecs
{
    struct system_update_context;
}

namespace oblo
{
    class resource_registry;
    class scene_renderer;

    /// @brief Gathers the environment components (skybox, fog, fog volumes) and forwards them to the scene renderer.
    class environment_system
    {
    public:
        void first_update(const ecs::system_update_context& ctx);
        void update(const ecs::system_update_context& ctx);

    private:
        scene_renderer* m_sceneRenderer{};
        const resource_registry* m_resourceRegistry{};
        dynamic_array<fog_volume_data> m_fogVolumes;
    };
};
