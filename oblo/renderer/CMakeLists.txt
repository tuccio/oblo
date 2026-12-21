oblo_add_library(renderer)

find_package(spirv-cross REQUIRED)
find_package(nrd REQUIRED)

target_link_libraries(
    oblo_renderer
    PUBLIC
    oblo::core
    oblo::ecs
    oblo::gpu::core
    oblo::metrics
    oblo::options
    PRIVATE
    oblo::log
    oblo::gpu::vulkan
    oblo::vulkan::compiler
    oblo::resource
    oblo::scene
    spirv-cross::spirv-cross
    nrd::nrd
)

oblo_add_data_folder(oblo::renderer::vulkan_shaders "${CMAKE_CURRENT_SOURCE_DIR}/resources")

set(OBLO_NRD_SHADERS_DIR "${CMAKE_CURRENT_BINARY_DIR}/nrd_shaders")
file(MAKE_DIRECTORY "${OBLO_NRD_SHADERS_DIR}")
set(_nrd_copied_hlsli 0)
foreach(_nrd_inc_dir ${nrd_INCLUDE_DIRS})
    file(GLOB _nrd_hlsli_files "${_nrd_inc_dir}/*.hlsli")
    foreach(_nrd_hlsli ${_nrd_hlsli_files})
        get_filename_component(_nrd_hlsli_name "${_nrd_hlsli}" NAME)
        if(_nrd_hlsli_name STREQUAL "NRD.hlsli")
            file(READ "${_nrd_hlsli}" _nrd_hlsli_content)
            # NRD 4.18.0 uses HLSL [flatten] without an #ifndef NRD_GLSL guard.
            # See https://github.com/NVIDIA-RTX/NRD/issues/118
            string(REPLACE "[flatten]" "#ifndef NRD_GLSL\n[flatten]\n#endif" _nrd_hlsli_content "${_nrd_hlsli_content}")
            file(WRITE "${OBLO_NRD_SHADERS_DIR}/${_nrd_hlsli_name}" "${_nrd_hlsli_content}")
        else()
            file(COPY "${_nrd_hlsli}" DESTINATION "${OBLO_NRD_SHADERS_DIR}")
        endif()
        math(EXPR _nrd_copied_hlsli "${_nrd_copied_hlsli} + 1")
    endforeach()
endforeach()
if(_nrd_copied_hlsli EQUAL 0)
    message(FATAL_ERROR "No *.hlsli files found in nrd_INCLUDE_DIRS (${nrd_INCLUDE_DIRS})")
endif()
oblo_add_data_folder(oblo::renderer::nrd_shaders "${OBLO_NRD_SHADERS_DIR}")

target_link_libraries(
    oblo_test_renderer
    PRIVATE
    oblo::app
    oblo::resource
    oblo::modules
    oblo::vulkan::engine
)