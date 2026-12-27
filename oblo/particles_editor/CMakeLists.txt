oblo_add_library(particles_editor SHARED)

oblo_register_editor_module(oblo::particles_editor)

target_link_libraries(
    oblo_particles_editor
    PRIVATE
    oblo::asset
    oblo::editor::common
    oblo::nodes::editor
    oblo::particles
    oblo::vulkan::compiler
)
