#pragma once

#include <oblo/core/flags.hpp>
#include <oblo/core/handle.hpp>
#include <oblo/core/hash.hpp>
#include <oblo/core/span.hpp>
#include <oblo/core/string/debug_label.hpp>
#include <oblo/core/types.hpp>
#include <oblo/gpu/enums.hpp>

#include <source_location>

namespace oblo
{
    struct stable_buffer_resource;
    struct stable_texture_resource;

    struct texture_resource_initializer
    {
        u32 width{};
        u32 height{};
        gpu::image_format format{};
        h64<stable_texture_resource> stableId{};
        debug_label debugLabel{std::source_location::current()};
        u32 depth{1};
        flags<gpu::image_usage> extraUsages{};
    };

    struct buffer_resource_initializer
    {
        u64 size{};
        span<const byte> data;
        h64<stable_buffer_resource> stableId{};
    };

    struct stable_id_gen
    {
        u64 seed{};

        stable_id_gen(std::source_location loc = std::source_location::current())
        {
            seed = hash_all64<hash>(string_view{loc.file_name()}, loc.line());
        }

        template <typename F, typename... T>
        h64<stable_texture_resource> make_texture(const F& first, const T&... args) const noexcept
        {
            const u64 v = hash_all64<hash>(seed, first, args...);
            return {v ? v : 1u};
        }

        template <typename F, typename... T>
        h64<stable_buffer_resource> make_buffer(const F& first, const T&... args) const noexcept
        {
            const u64 v = hash_all64<hash>(seed, first, args...);
            return {v ? v : 1u};
        }
    };
}