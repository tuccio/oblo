#pragma once

#include <oblo/core/flags.hpp>
#include <oblo/core/span.hpp>
#include <oblo/core/string/debug_label.hpp>
#include <oblo/core/types.hpp>
#include <oblo/gpu/enums.hpp>

namespace oblo
{
    struct texture_resource_initializer
    {
        u32 width{};
        u32 height{};
        gpu::image_format format{};
        bool isStable{};
        debug_label debugLabel{std::source_location::current()};
        u32 depth{1};
        flags<gpu::image_usage> extraUsages{};
    };

    struct buffer_resource_initializer
    {
        u64 size{};
        span<const byte> data;
        bool isStable{};
    };
}