#pragma once

#include <oblo/core/handle_flat_pool_map.hpp>
#include <oblo/ecs/forward.hpp>
#include <oblo/ecs/utility/entity_map.hpp>
#include <oblo/graphics/systems/graphics_options.hpp>
#include <oblo/options/option_proxy.hpp>
#include <oblo/renderer/graph/frame_graph_template.hpp>

namespace oblo::ecs
{
    struct system_update_context;
}

namespace oblo
{
    struct option;

    class options_manager;
    class scene_renderer;

    class lighting_system
    {
    public:
        lighting_system();
        lighting_system(const lighting_system&) = delete;
        lighting_system(lighting_system&&) noexcept = delete;

        ~lighting_system();

        lighting_system& operator=(const lighting_system&) = delete;
        lighting_system& operator=(lighting_system&&) noexcept = delete;

        void first_update(const ecs::system_update_context& ctx);
        void update(const ecs::system_update_context& ctx);

    private:
        struct shadow_directional;

    private:
        scene_renderer* m_sceneRenderer{};
        const options_manager* m_optionsManager{};
        frame_graph_template m_rtShadows;
        ecs::entity_map<shadow_directional> m_shadows;
        option_proxy_struct<surfels_gi_options> m_giOptions;
        option_proxy_struct<rtao_options> m_rtaoOptions;
        option_proxy_struct<rtshadows_options> m_rtShadowsOptions;
        option_proxy_struct<nrd_options> m_nrdOptions;
        option_proxy_struct<tone_mapping_options> m_toneMappingOptions;
        option_proxy_struct<reflections_options> m_reflectionsOptions;
        option_proxy_struct<refraction_options> m_refractionOptions;
        option_proxy_struct<sss_options> m_sssOptions;
        option_proxy_struct<fog_options> m_fogOptions;
    };
};
