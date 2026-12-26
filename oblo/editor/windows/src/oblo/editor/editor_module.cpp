#include <oblo/editor/editor_module.hpp>

#include <oblo/core/service_registry.hpp>
#include <oblo/core/unique_ptr.hpp>
#include <oblo/editor/services/editor_state.hpp>
#include <oblo/editor/window_module.hpp>
#include <oblo/metrics/metrics_module.hpp>
#include <oblo/modules/module_initializer.hpp>
#include <oblo/options/options_provider.hpp>
#include <oblo/reflection/codegen/registration.hpp>

namespace oblo::editor
{
    struct editor_modules_provider final : window_modules_provider
    {
        void fetch_window_modules(dynamic_array<unique_ptr<window_module>>&) const override
        {
        }
    };

    bool editor_module::startup(const module_initializer& initializer)
    {
        module_manager::get().load<metrics_module>();
        reflection::gen::load_module_and_register();

        initializer.services->add<editor_modules_provider>().as<window_modules_provider>().unique();

        constexpr auto addOptions = [](deque<option_descriptor>& out)
        {
            out.push_back({
                .kind = property_kind::boolean,
                .id = editor_options::ReopenLastScene,
                .name = "Reopen Last Scene",
                .category = "Editor",
                .defaultValue = property_value_wrapper{true},
            });
        };

        initializer.services->add<lambda_options_provider<decltype(addOptions)>>().as<options_provider>().unique();
        return true;
    }

    void editor_module::shutdown() {}
}
