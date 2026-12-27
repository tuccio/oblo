oblo_add_library(runtime SHARED)

oblo_register_core_module_loader(oblo::runtime)

target_link_libraries(
    oblo_runtime
    PUBLIC
    oblo::ecs
    oblo::graphics
    oblo::input
    oblo::metrics
    oblo::modules
    oblo::properties
    oblo::reflection
    oblo::scene
    oblo::ui::core
)