#pragma once

#include <oblo/core/span.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/core/string/string_view.hpp>
#include <oblo/core/types.hpp>
#include <oblo/vulkan/compiler/shader_compiler.hpp>

namespace oblo
{
    class frame_allocator;
}

namespace oblo::vk
{
    class shader_cache
    {
    public:
        OBLO_VULKAN_COMPILER_API bool init(string_view dir);

        OBLO_VULKAN_COMPILER_API void set_glsl_compiler(shader_compiler* glslCompiler);
        OBLO_VULKAN_COMPILER_API shader_compiler* get_glsl_compiler() const;

        OBLO_VULKAN_COMPILER_API void set_slang_compiler(shader_compiler* slangCompiler);
        OBLO_VULKAN_COMPILER_API shader_compiler* get_slang_compiler() const;

        OBLO_VULKAN_COMPILER_API void set_cache_enabled(bool enable);

        OBLO_VULKAN_COMPILER_API shader_compiler::result find_or_compile(frame_allocator& allocator,
            cstring_view filePath,
            shader_stage stage,
            const shader_preprocessor_options& preprocessorOptions,
            const shader_compiler_options& compilerOptions,
            string_view debugName);

    private:
        string_builder m_path;
        shader_compiler* m_glslCompiler{};
        shader_compiler* m_slangCompiler{};
        bool m_cacheEnabled{};
    };
}