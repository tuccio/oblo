oblo_add_library(renderer
    NAMESPACE oblo::ui
)

target_link_libraries(
    oblo_ui_renderer
    PUBLIC
    oblo::core
    oblo::renderer
    oblo::ui::core
    oblo::vulkan::engine
)

oblo_add_data_folder(oblo::ui::renderer::data "${CMAKE_CURRENT_SOURCE_DIR}/resources")
