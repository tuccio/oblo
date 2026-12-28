oblo_add_library(
    asset
    NAMESPACE oblo::particles
)

target_link_libraries(
    oblo_particles_asset
    PUBLIC
    oblo::asset
    oblo::ast
    oblo::core
    oblo::nodes::common
    oblo::nodes::core
    oblo::particles
    oblo::properties
)
