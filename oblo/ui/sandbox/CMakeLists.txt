oblo_add_executable(ui_layout_sandbox)

target_link_libraries(
    ui_layout_sandbox
    PRIVATE
    oblo::app
    oblo::input
    oblo::log
    oblo::modules
    oblo::options
    oblo::renderer
    oblo::ui::core
    oblo::ui::renderer
    oblo::vulkan::engine
)

oblo_symlink_to_data_folder(
    ui_layout_sandbox
    oblo::ui::renderer::data
    "$<TARGET_FILE_DIR:ui_layout_sandbox>/ui_layout"
)
