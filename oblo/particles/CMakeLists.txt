oblo_add_library(particles)

target_link_libraries(
    oblo_particles
    PUBLIC
    oblo::ast
    oblo::core
    oblo::nodes::common
    oblo::nodes::core
    oblo::properties
)
