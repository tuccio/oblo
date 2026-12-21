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

set(OBLO_NRD_SHADERS_DIR "")
foreach(_nrd_inc_dir ${nrd_INCLUDE_DIRS})
    file(GLOB _nrd_hlsli_files "${_nrd_inc_dir}/*.hlsli")
    if(_nrd_hlsli_files)
        set(OBLO_NRD_SHADERS_DIR "${_nrd_inc_dir}")
        break()
    endif()
endforeach()
if(NOT OBLO_NRD_SHADERS_DIR)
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