oblo_add_library(particles)

target_link_libraries(
    oblo_particles
    PUBLIC
    oblo::annotations
    oblo::asset
    oblo::ast
    oblo::core
    oblo::nodes::common
    oblo::nodes::core
    oblo::properties
    oblo::resource
)
