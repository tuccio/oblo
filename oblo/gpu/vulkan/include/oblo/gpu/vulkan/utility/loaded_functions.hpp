#pragma once

#include <vulkan/vulkan_core.h>

namespace oblo::gpu::vk
{
    struct loaded_functions
    {
        PFN_vkCmdDrawMeshTasksEXT vkCmdDrawMeshTasksEXT;
        PFN_vkCmdDrawMeshTasksIndirectEXT vkCmdDrawMeshTasksIndirectEXT;
        PFN_vkCmdDrawMeshTasksIndirectCountEXT vkCmdDrawMeshTasksIndirectCountEXT;

        PFN_vkCreateAccelerationStructureKHR vkCreateAccelerationStructureKHR;
        PFN_vkDestroyAccelerationStructureKHR vkDestroyAccelerationStructureKHR;
        PFN_vkGetAccelerationStructureBuildSizesKHR vkGetAccelerationStructureBuildSizesKHR;
        PFN_vkCmdBuildAccelerationStructuresKHR vkCmdBuildAccelerationStructuresKHR;
        PFN_vkGetAccelerationStructureDeviceAddressKHR vkGetAccelerationStructureDeviceAddressKHR;
        PFN_vkCreateRayTracingPipelinesKHR vkCreateRayTracingPipelinesKHR;
        PFN_vkGetRayTracingShaderGroupHandlesKHR vkGetRayTracingShaderGroupHandlesKHR;
        PFN_vkCmdTraceRaysKHR vkCmdTraceRaysKHR;
        PFN_vkCmdTraceRaysIndirectKHR vkCmdTraceRaysIndirectKHR;

#ifdef VK_KHR_pipeline_executable_properties
        PFN_vkGetPipelineExecutablePropertiesKHR vkGetPipelineExecutablePropertiesKHR;
        PFN_vkGetPipelineExecutableStatisticsKHR vkGetPipelineExecutableStatisticsKHR;
#endif

#ifdef VK_KHR_performance_query
        PFN_vkEnumeratePhysicalDeviceQueueFamilyPerformanceQueryCountersKHR
            vkEnumeratePhysicalDeviceQueueFamilyPerformanceQueryCountersKHR;
        PFN_vkGetPhysicalDeviceQueueFamilyPerformanceQueryPassesKHR
            vkGetPhysicalDeviceQueueFamilyPerformanceQueryPassesKHR;
        PFN_vkAcquireProfilingLockKHR vkAcquireProfilingLockKHR;
        PFN_vkReleaseProfilingLockKHR vkReleaseProfilingLockKHR;
#endif
    };
}