oblo_add_library(
    common
    NAMESPACE oblo::editor
)

target_link_libraries(
    oblo_editor_common
    PUBLIC
    oblo::core
    oblo::ecs
    oblo::editor::core
    oblo::ui::core
    oblo::ui::renderer
)