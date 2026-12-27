#pragma once

#include <oblo/core/deque.hpp>
#include <oblo/core/span.hpp>
#include <oblo/core/string/cstring_view.hpp>
#include <oblo/core/string/string_view.hpp>
#include <oblo/core/types.hpp>
#include <oblo/core/unique_ptr.hpp>
#include <oblo/vulkan/compiler/shader_stage.hpp>

namespace oblo::vk
{
    struct shader_source_module
    {
        string_view name;
        string_view source;
    };

    struct shader_preprocessor_options
    {
        /// @brief It can be used to skip emitting line directives, which might confuse SPIR-V tooling in some cases
        bool emitLineDirectives{true};

        /// @brief An optional preamble that will be added at the top of the shader, right after the version directive
        string_view preamble;

        /// @brief Optional structured preprocessor defines (e.g. "FOO=1" or "BAR 2")
        span<const string_view> defines{};

        /// @brief Optional in-memory source module (e.g. Slang generated constants)
        string_view linkConstantsSource{};

        /// @brief Module name for linkConstantsSource (generic; e.g. "oblo_gen")
        string_view linkConstantsModuleName{"link_constants"};

        /// @brief Entry point name to compile (used by Slang; defaults to "main")
        string_view entryPoint{"main"};

        /// @brief Optional additional in-memory Slang modules (e.g. generated particle graph)
        span<const shader_source_module> extraModules{};
    };

    struct shader_compiler_options
    {
        /// @brief Optimize the SPIR-V shader
        bool codeOptimization{false};

        /// @brief Add source-level debug info to the SPIR-V
        bool generateDebugInfo{false};

        /// @brief Allow SPV_KHR_non_semantic_info (debug info / DebugPrintf)
        bool allowNonSemanticInfo{false};

        /// @brief Path to the source file, allows the SPIR-V output to reference the file correctly when including
        /// debug info.
        cstring_view sourceCodeFilePath{};
    };

    struct shader_compiler_config
    {
        span<const string_view> includeDirectories;
    };

    class shader_compiler
    {
    public:
        class result;
        class result_core;

    public:
        virtual ~shader_compiler() = default;

        virtual void init(const shader_compiler_config& config) = 0;

        virtual result preprocess_from_file(allocator& allocator,
            cstring_view path,
            shader_stage stage,
            const shader_preprocessor_options& options) = 0;

        virtual result compile(result r, const shader_compiler_options& options) = 0;
    };

    class shader_compiler::result
    {
    public:
        OBLO_VULKAN_COMPILER_API result();
        OBLO_VULKAN_COMPILER_API result(unique_ptr<shader_compiler::result_core> core);
        result(const result&) = delete;
        OBLO_VULKAN_COMPILER_API result(result&&) noexcept;

        result& operator=(const result&) = delete;
        OBLO_VULKAN_COMPILER_API result& operator=(result&&) noexcept;

        OBLO_VULKAN_COMPILER_API ~result();

        OBLO_VULKAN_COMPILER_API bool has_errors() const;

        OBLO_VULKAN_COMPILER_API string_view get_error_message() const;

        OBLO_VULKAN_COMPILER_API string_view get_source_code() const;

        OBLO_VULKAN_COMPILER_API void get_source_files(deque<string_view>& sourceFiles) const;

        OBLO_VULKAN_COMPILER_API span<const u32> get_spirv() const;

    private:
        unique_ptr<shader_compiler::result_core> m_core;
    };
}