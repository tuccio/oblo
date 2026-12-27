#pragma once

#include <oblo/core/span.hpp>
#include <oblo/core/string/hashed_string_view.hpp>
#include <oblo/core/string/string_view.hpp>
#include <oblo/renderer/draw/shader_bytecode.hpp>

namespace oblo
{
    struct compute_pass_initializer
    {
        string_view name;
        string_view shaderSourcePath;
        string_view entryPoint{"main"};
    };

    struct compute_pipeline_initializer
    {
        span<const hashed_string_view> defines;
        shader_bytecode bytecode{};
    };
}