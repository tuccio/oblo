#pragma once

#include <oblo/core/span.hpp>
#include <oblo/core/string/string_view.hpp>
#include <oblo/core/types.hpp>
#include <oblo/gpu/enums.hpp>

namespace oblo
{
    struct shader_bytecode
    {
        gpu::shader_module_format format{gpu::shader_module_format::spirv};
        span<const byte> data{};
        string_view entryPoint{"main"};
        u64 contentHash{0};
    };
}
