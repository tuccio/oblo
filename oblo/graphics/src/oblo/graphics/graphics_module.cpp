#include <oblo/graphics/graphics_module.hpp>

#include <oblo/core/service_registry.hpp>
#include <oblo/core/service_registry_builder.hpp>
#include <oblo/core/struct_apply.hpp>
#include <oblo/ecs/services/world_builder.hpp>
#include <oblo/ecs/systems/system_graph_builder.hpp>
#include <oblo/graphics/services/scene_renderer.hpp>
#include <oblo/graphics/systems/animation_system.hpp>
#include <oblo/graphics/systems/draw_registry_system.hpp>
#include <oblo/graphics/systems/environment_system.hpp>
#include <oblo/graphics/systems/graphics_options.hpp>
#include <oblo/graphics/systems/lighting_system.hpp>
#include <oblo/graphics/systems/mesh_system.hpp>
#include <oblo/graphics/systems/particle_emitter_system.hpp>
#include <oblo/graphics/systems/viewport_system.hpp>
#include <oblo/math/color.hpp>
#include <oblo/modules/module_initializer.hpp>
#include <oblo/options/options_module.hpp>
#include <oblo/particles/particle_resources.hpp>
#include <oblo/reflection/codegen/registration.hpp>
#include <oblo/renderer/draw/draw_registry.hpp>
#include <oblo/renderer/draw/resource_cache.hpp>
#include <oblo/renderer/renderer.hpp>
#include <oblo/resource/descriptors/resource_type_descriptor.hpp>
#include <oblo/resource/providers/resource_types_provider.hpp>
#include <oblo/scene/systems/barriers.hpp>
#include <oblo/vulkan/vulkan_engine_module.hpp>

namespace oblo
{
    namespace
    {
        class particle_resource_types_provider final : public resource_types_provider
        {
        public:
            void fetch_resource_types(deque<resource_type_descriptor>& outResourceTypes) const override
            {
                outResourceTypes.push_back({
                    .typeId = get_type_id<compiled_particle_system>(),
                    .typeUuid = resource_type<compiled_particle_system>,
                    .create = []() -> void* { return new compiled_particle_system{}; },
                    .destroy = [](void* ptr) { delete static_cast<compiled_particle_system*>(ptr); },
                    .load = [](void* r, cstring_view source, const any&) -> expected<>
                    { return load(*static_cast<compiled_particle_system*>(r), source); },
                });

                outResourceTypes.push_back({
                    .typeId = get_type_id<compiled_shader_blob>(),
                    .typeUuid = resource_type<compiled_shader_blob>,
                    .create = []() -> void* { return new compiled_shader_blob{}; },
                    .destroy = [](void* ptr) { delete static_cast<compiled_shader_blob*>(ptr); },
                    .load = [](void* r, cstring_view source, const any&) -> expected<>
                    { return load(*static_cast<compiled_shader_blob*>(r), source); },
                });
            }
        };
    }

    bool graphics_module::startup(const module_initializer& initializer)
    {
        reflection::gen::load_module_and_register();

        module_manager::get().load<vk::vulkan_engine_module>();

        initializer.services->add<particle_resource_types_provider>().as<resource_types_provider>().unique();

        initializer.services->add<ecs::world_builder>().unique({
            .services =
                [](service_registry_builder& builder)
            {
                builder.add<renderer>().build(
                    [](service_builder<renderer> builder)
                    {
                        auto* const vkEngine = module_manager::get().find<vk::vulkan_engine_module>();
                        builder.externally_owned(&vkEngine->get_renderer());
                    });

                builder.add<scene_renderer>().require<renderer, draw_registry>().build(
                    [](service_builder<scene_renderer> builder)
                    {
                        auto& r = *builder.find<renderer>();
                        auto& drawRegistry = *builder.find<draw_registry>();

                        builder.unique(r.get_frame_graph(), drawRegistry);
                    });

                builder.add<resource_cache>().require<renderer>().build(
                    [](service_builder<resource_cache> builder)
                    {
                        auto& r = *builder.find<renderer>();
                        builder.externally_owned(&r.get_resource_cache());
                    });

                builder.add<draw_registry>().require<renderer, ecs::entity_registry, const resource_registry>().build(
                    [](service_builder<draw_registry> builder)
                    {
                        auto& r = *builder.find<renderer>();
                        auto& entities = *builder.find<ecs::entity_registry>();
                        auto& resourceRegistry = *builder.find<const resource_registry>();

                        auto* drawRegistry = builder.unique();

                        drawRegistry->init(r.get_gpu_instance(),
                            r.get_staging_buffer(),
                            r.get_string_interner(),
                            entities,
                            resourceRegistry,
                            r.get_instance_data_type_registry());
                    });
            },
            .systems =
                [](ecs::system_graph_builder& builder)
            {
                builder.add_system<animation_system>().before<barriers::transform_update>();

                builder.add_system<lighting_system>()
                    .after<barriers::renderer_extract>()
                    .before<barriers::renderer_update>();

                builder.add_system<viewport_system>()
                    .after<barriers::renderer_extract>()
                    .before<barriers::renderer_update>();

                builder.add_system<mesh_system>()
                    .after<barriers::renderer_extract>()
                    .before<barriers::renderer_update>();

                builder.add_system<environment_system>()
                    .after<barriers::renderer_extract>()
                    .before<barriers::renderer_update>();

                builder.add_system<particle_emitter_system>()
                    .after<barriers::renderer_extract>()
                    .before<barriers::renderer_update>();

                builder.add_system<draw_registry_system>().after<barriers::renderer_update>();
            },
        });

        option_proxy_struct<surfels_gi_options,
            rtao_options,
            rtshadows_options,
            nrd_options,
            tone_mapping_options,
            reflections_options,
            refraction_options,
            sss_options,
            fog_options>::register_options(*initializer.services);

        return true;
    }

    void graphics_module::shutdown() {}
}