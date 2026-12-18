#pragma once

#include <oblo/core/flags.hpp>
#include <oblo/core/iterator/flags_range.hpp>
#include <oblo/core/unreachable.hpp>
#include <oblo/gpu/enums.hpp>

#include <vulkan/vulkan_core.h>

namespace oblo::gpu::vk
{
    inline VkFormat convert_enum(gpu::data_format format)
    {
        return VkFormat(format);
    }

    inline VkIndexType convert_enum(gpu::mesh_index_type indexType)
    {
        switch (indexType)
        {
        case gpu::mesh_index_type::none:
            return VK_INDEX_TYPE_NONE_KHR;

        case gpu::mesh_index_type::u8:
            return VK_INDEX_TYPE_UINT8_KHR;

        case gpu::mesh_index_type::u16:
            return VK_INDEX_TYPE_UINT16;

        case gpu::mesh_index_type::u32:
            return VK_INDEX_TYPE_UINT32;

        default:
            unreachable();
        }
    }

    inline VkSampleCountFlagBits convert_enum(samples_count samples)
    {
        switch (samples)
        {
        case samples_count::one:
            return VK_SAMPLE_COUNT_1_BIT;

        default:
            return VK_SAMPLE_COUNT_FLAG_BITS_MAX_ENUM;
        }
    }

    inline VkImageType convert_image_type(image_type type)
    {
        switch (type)
        {
        case image_type::plain_1d:
            return VK_IMAGE_TYPE_1D;

        case image_type::plain_2d:
            return VK_IMAGE_TYPE_2D;

        case image_type::plain_3d:
            return VK_IMAGE_TYPE_3D;

        case image_type::cubemap:
            return VK_IMAGE_TYPE_2D;

        default:
            unreachable();
        }
    }

    inline VkImageViewType convert_image_view_type(image_type type)
    {
        switch (type)
        {
        case image_type::plain_1d:
            return VK_IMAGE_VIEW_TYPE_1D;

        case image_type::plain_2d:
            return VK_IMAGE_VIEW_TYPE_2D;

        case image_type::plain_3d:
            return VK_IMAGE_VIEW_TYPE_3D;

        case image_type::cubemap:
            return VK_IMAGE_VIEW_TYPE_CUBE;

        default:
            unreachable();
        }
    }

    inline VkImageUsageFlagBits convert_enum(image_usage usage)
    {
        switch (usage)
        {
        case image_usage::depth_stencil:
            return VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;

        case image_usage::color_attachment:
            return VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;

        case image_usage::shader_sample:
            return VK_IMAGE_USAGE_SAMPLED_BIT;

        case image_usage::transfer_destination:
            return VK_IMAGE_USAGE_TRANSFER_DST_BIT;

        case image_usage::transfer_source:
            return VK_IMAGE_USAGE_TRANSFER_SRC_BIT;

        case image_usage::storage:
            return VK_IMAGE_USAGE_STORAGE_BIT;

        default:
            unreachable();
        };
    }

    inline VkBufferUsageFlagBits convert_enum(buffer_usage usage)
    {
        OBLO_ASSERT(usage < buffer_usage::enum_max);

        switch (usage)
        {
        case buffer_usage::storage:
            return VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;

        case buffer_usage::uniform:
            return VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;

        case buffer_usage::vertex:
            return VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;

        case buffer_usage::index:
            return VK_BUFFER_USAGE_INDEX_BUFFER_BIT;

        case buffer_usage::indirect:
            return VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;

        case buffer_usage::transfer_source:
            return VK_BUFFER_USAGE_TRANSFER_SRC_BIT;

        case buffer_usage::transfer_destination:
            return VK_BUFFER_USAGE_TRANSFER_DST_BIT;

        case buffer_usage::device_address:
            return VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;

        case buffer_usage::acceleration_structure_build_input:
            return VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;

        case buffer_usage::acceleration_structure_storage:
            return VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR;

        default:
            unreachable();
        }
    }

    inline VkImageAspectFlagBits convert_enum(image_aspect usage)
    {
        OBLO_ASSERT(usage < image_aspect::enum_max);

        switch (usage)
        {
        case image_aspect::color:
            return VK_IMAGE_ASPECT_COLOR_BIT;

        case image_aspect::depth:
            return VK_IMAGE_ASPECT_DEPTH_BIT;

        default:
            unreachable();
        }
    }

    inline VkFilter convert_enum(sampler_filter filter)
    {
        switch (filter)
        {
        case sampler_filter::nearest:
            return VK_FILTER_NEAREST;
        case sampler_filter::linear:
            return VK_FILTER_LINEAR;
        default:
            unreachable();
        }
    }

    inline VkSamplerAddressMode convert_enum(sampler_address_mode mode)
    {
        switch (mode)
        {
        case sampler_address_mode::repeat:
            return VK_SAMPLER_ADDRESS_MODE_REPEAT;
        case sampler_address_mode::mirrored_repeat:
            return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
        case sampler_address_mode::clamp_to_edge:
            return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        case sampler_address_mode::clamp_to_border:
            return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        case sampler_address_mode::mirror_clamp_to_edge:
            return VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE;
        default:
            unreachable();
        }
    }

    inline VkCompareOp convert_enum(compare_op op)
    {
        switch (op)
        {
        case compare_op::never:
            return VK_COMPARE_OP_NEVER;
        case compare_op::less:
            return VK_COMPARE_OP_LESS;
        case compare_op::equal:
            return VK_COMPARE_OP_EQUAL;
        case compare_op::less_or_equal:
            return VK_COMPARE_OP_LESS_OR_EQUAL;
        case compare_op::greater:
            return VK_COMPARE_OP_GREATER;
        case compare_op::not_equal:
            return VK_COMPARE_OP_NOT_EQUAL;
        case compare_op::greater_or_equal:
            return VK_COMPARE_OP_GREATER_OR_EQUAL;
        case compare_op::always:
            return VK_COMPARE_OP_ALWAYS;
        default:
            unreachable();
        }
    }

    constexpr VkBorderColor convert_enum(gpu::border_color c) noexcept
    {
        switch (c)
        {
        case gpu::border_color::float_transparent_black:
            return VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
        case gpu::border_color::int_transparent_black:
            return VK_BORDER_COLOR_INT_TRANSPARENT_BLACK;
        case gpu::border_color::float_opaque_black:
            return VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;
        case gpu::border_color::int_opaque_black:
            return VK_BORDER_COLOR_INT_OPAQUE_BLACK;
        case gpu::border_color::float_opaque_white:
            return VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
        case gpu::border_color::int_opaque_white:
            return VK_BORDER_COLOR_INT_OPAQUE_WHITE;
        default:
            unreachable();
        }
    }

    inline VkMemoryPropertyFlagBits convert_enum(memory_requirement r)
    {
        switch (r)
        {
        case memory_requirement::host_visible:
            return VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
        case memory_requirement::device_local:
            return VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        default:
            unreachable();
        }
    }

    inline VkSamplerMipmapMode convert_enum(sampler_mipmap_mode mode)
    {
        switch (mode)
        {
        case sampler_mipmap_mode::nearest:
            return VK_SAMPLER_MIPMAP_MODE_NEAREST;
        case sampler_mipmap_mode::linear:
            return VK_SAMPLER_MIPMAP_MODE_LINEAR;
        default:
            unreachable();
        }
    }

    inline VkVertexInputRate convert_enum(vertex_input_rate rate)
    {
        switch (rate)
        {
        case vertex_input_rate::instance:
            return VK_VERTEX_INPUT_RATE_INSTANCE;

        case vertex_input_rate::vertex:
            return VK_VERTEX_INPUT_RATE_VERTEX;

        default:
            unreachable();
        }
    }

    inline VkShaderStageFlagBits convert_enum(shader_stage stage)
    {
        switch (stage)
        {
        case shader_stage::vertex:
            return VK_SHADER_STAGE_VERTEX_BIT;

        case shader_stage::geometry:
            return VK_SHADER_STAGE_GEOMETRY_BIT;

        case shader_stage::fragment:
            return VK_SHADER_STAGE_FRAGMENT_BIT;

        case shader_stage::compute:
            return VK_SHADER_STAGE_COMPUTE_BIT;

        case shader_stage::raygen:
            return VK_SHADER_STAGE_RAYGEN_BIT_KHR;
        case shader_stage::miss:
            return VK_SHADER_STAGE_MISS_BIT_KHR;

        case shader_stage::closest_hit:
            return VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR;

        case shader_stage::intersection:
            return VK_SHADER_STAGE_INTERSECTION_BIT_KHR;

        case shader_stage::callable:
            return VK_SHADER_STAGE_CALLABLE_BIT_KHR;

        case shader_stage::mesh:
            return VK_SHADER_STAGE_MESH_BIT_EXT;

        case shader_stage::task:
            return VK_SHADER_STAGE_TASK_BIT_EXT;

        case shader_stage::tessellation_control:
            return VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT;

        case shader_stage::tessellation_evaluation:
            return VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT;

        case shader_stage::any_hit:
            return VK_SHADER_STAGE_ANY_HIT_BIT_KHR;

        default:
            unreachable();
        }
    }

    inline VkDescriptorType convert_enum(resource_binding_kind kind)
    {
        switch (kind)
        {
        case resource_binding_kind::uniform:
            return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        case resource_binding_kind::storage_buffer:
            return VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        case resource_binding_kind::storage_image:
            return VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        case resource_binding_kind::sampler:
            return VK_DESCRIPTOR_TYPE_SAMPLER;
        case resource_binding_kind::sampled_image:
            return VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        case resource_binding_kind::image_with_sampler:
            return VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        case resource_binding_kind::acceleration_structure:
            return VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
        default:
            unreachable();
        }
    }

    inline VkRayTracingShaderGroupTypeKHR convert_enum(raytracing_hit_type type)
    {
        switch (type)
        {
        case raytracing_hit_type::triangle:
            return VK_RAY_TRACING_SHADER_GROUP_TYPE_TRIANGLES_HIT_GROUP_KHR;

        case raytracing_hit_type::procedural:
            return VK_RAY_TRACING_SHADER_GROUP_TYPE_PROCEDURAL_HIT_GROUP_KHR;

        default:
            unreachable();
        }
    }

    inline VkAccelerationStructureTypeKHR convert_enum(acceleration_structure_type type)
    {
        switch (type)
        {
        case acceleration_structure_type::top_level:
            return VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;

        case acceleration_structure_type::bottom_level:
            return VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;

        default:
            unreachable();
        }
    }

    inline VkBuildAccelerationStructureFlagBitsKHR convert_enum(acceleration_structure_build_flag flag)
    {
        switch (flag)
        {
        case acceleration_structure_build_flag::allow_update:
            return VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR;

        case acceleration_structure_build_flag::allow_compaction:
            return VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_COMPACTION_BIT_KHR;

        case acceleration_structure_build_flag::prefer_fast_trace:
            return VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;

        case acceleration_structure_build_flag::prefer_fast_build:
            return VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR;

        case acceleration_structure_build_flag::low_memory:
            return VK_BUILD_ACCELERATION_STRUCTURE_LOW_MEMORY_BIT_KHR;

        default:
            unreachable();
        }
    }

    inline VkBuildAccelerationStructureModeKHR convert_enum(acceleration_structure_build_mode mode)
    {
        switch (mode)
        {
        case acceleration_structure_build_mode::build:
            return VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;

        case acceleration_structure_build_mode::update:
            return VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR;

        default:
            unreachable();
        }
    }

    inline VkGeometryFlagBitsKHR convert_enum(acceleration_structure_geometry_flag flag)
    {
        switch (flag)
        {
        case acceleration_structure_geometry_flag::opaque:
            return VK_GEOMETRY_OPAQUE_BIT_KHR;

        case acceleration_structure_geometry_flag::no_duplicate_any_hit_invocation:
            return VK_GEOMETRY_NO_DUPLICATE_ANY_HIT_INVOCATION_BIT_KHR;

        default:
            unreachable();
        }
    }

    inline VkGeometryInstanceFlagBitsKHR convert_enum(acceleration_structure_instance_flag flag)
    {
        switch (flag)
        {
        case acceleration_structure_instance_flag::triangle_facing_cull_disable:
            return VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;

        case acceleration_structure_instance_flag::triangle_flip_facing:
            return VK_GEOMETRY_INSTANCE_TRIANGLE_FLIP_FACING_BIT_KHR;

        case acceleration_structure_instance_flag::force_opaque:
            return VK_GEOMETRY_INSTANCE_FORCE_OPAQUE_BIT_KHR;

        case acceleration_structure_instance_flag::force_no_opaque:
            return VK_GEOMETRY_INSTANCE_FORCE_NO_OPAQUE_BIT_KHR;

        default:
            unreachable();
        }
    }

    namespace detail
    {
        template <typename R, typename T>
        OBLO_FORCEINLINE R convert_enum_flags_impl(flags<T> usages)
        {
            R r{};

            for (const T usage : flags_range{usages})
            {
                r |= convert_enum(usage);
            }

            return r;
        }
    }

    inline VkImageUsageFlags convert_enum_flags(flags<image_usage> usages)
    {
        return detail::convert_enum_flags_impl<VkImageUsageFlags>(usages);
    }

    inline VkBufferUsageFlags convert_enum_flags(flags<buffer_usage> usages)
    {
        return detail::convert_enum_flags_impl<VkBufferUsageFlags>(usages);
    }

    inline VkImageAspectFlags convert_enum_flags(flags<image_aspect> aspectMask)
    {
        return detail::convert_enum_flags_impl<VkImageAspectFlags>(aspectMask);
    }

    inline VkMemoryPropertyFlags convert_enum_flags(flags<memory_requirement> r)
    {
        return detail::convert_enum_flags_impl<VkMemoryPropertyFlags>(r);
    }

    inline VkShaderStageFlags convert_enum_flags(flags<shader_stage> r)
    {
        return detail::convert_enum_flags_impl<VkShaderStageFlags>(r);
    }

    inline VkBuildAccelerationStructureFlagsKHR convert_enum_flags(flags<acceleration_structure_build_flag> r)
    {
        return detail::convert_enum_flags_impl<VkBuildAccelerationStructureFlagsKHR>(r);
    }

    inline VkGeometryFlagsKHR convert_enum_flags(flags<acceleration_structure_geometry_flag> r)
    {
        return detail::convert_enum_flags_impl<VkGeometryFlagsKHR>(r);
    }

    inline VkGeometryInstanceFlagsKHR convert_enum_flags(flags<acceleration_structure_instance_flag> r)
    {
        return detail::convert_enum_flags_impl<VkGeometryInstanceFlagsKHR>(r);
    }
}