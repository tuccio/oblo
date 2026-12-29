oblo_add_library(particles)

target_link_libraries(
    oblo_particles
    PUBLIC
    oblo::annotations
    oblo::core
    oblo::nodes::core
    oblo::resource
    PRIVATE
    oblo::properties
)
