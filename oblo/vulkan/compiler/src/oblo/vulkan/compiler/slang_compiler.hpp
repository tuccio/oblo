#pragma once

#include <oblo/core/string/string_builder.hpp>
#include <oblo/vulkan/compiler/shader_compiler.hpp>

namespace oblo::vk
{
    class slangc_compiler final : public shader_compiler
    {
    public:
        bool find_slangc();
        void set_work_directory(string_view workDirectory);

        void init(const shader_compiler_config& config) override;

        result preprocess_from_file(allocator& allocator,
            cstring_view path,
            shader_stage stage,
            const shader_preprocessor_options& options) override;

        result compile(result r, const shader_compiler_options& options) override;

    private:
        string_builder m_workDirectory;
        string_builder m_slangcPath;
        dynamic_array<string_builder> m_includeDirs;
        u32 m_counter{};
    };
}
