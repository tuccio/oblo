#include <oblo/core/service_registry.hpp>
#include <oblo/core/string/cstring_view.hpp>
#include <oblo/ecs/services/world_builder.hpp>
#include <oblo/ecs/systems/system_graph_builder.hpp>
#include <oblo/modules/module_initializer.hpp>
#include <oblo/modules/module_interface.hpp>
#include <oblo/modules/utility/registration.hpp>
#include <oblo/reflection/codegen/registration.hpp>
#include <oblo/resource/descriptors/resource_type_descriptor.hpp>
#include <oblo/resource/providers/resource_types_provider.hpp>
#include <oblo/scene/systems/barriers.hpp>
#include <oblo/scene/systems/usages.hpp>
#include <oblo/script/behaviour/script_behaviour_system.hpp>
#include <oblo/script/resources/compiled_script.hpp>
#include <oblo/script/resources/traits.hpp>

namespace oblo
{
    class script_resource_module final : public module_interface
    {
    public:
        bool startup(const module_initializer& initializer) override
        {
            reflection::gen::load_module_and_register();

            initializer.services->add<ecs::world_builder>().unique({
                .systems =
                    [](ecs::system_graph_builder& b)
                {
                    if (!b.usages().contains(system_graph_usages::no_scripts))
                    {
                        b.add_system<script_behaviour_system>().before<barriers::transform_update>();
                    }
                },
            });

            return true;
        }

        bool finalize() override
        {
            return true;
        }

        void shutdown() override {}
    };
}

OBLO_MODULE_REGISTER(oblo::script_resource_module)