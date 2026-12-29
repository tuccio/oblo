oblo_add_library(
    editor SHARED
    NAMESPACE oblo::particles
)

oblo_register_editor_module(oblo::particles::editor)

find_package(iconfontcppheaders REQUIRED)

target_link_libraries(
    oblo_particles_editor
    PRIVATE
    oblo::asset
    oblo::editor::common
    oblo::graphics
    oblo::nodes::editor
    oblo::particles
    oblo::particles::asset
    oblo::vulkan::compiler
    iconfontcppheaders::iconfontcppheaders
)
