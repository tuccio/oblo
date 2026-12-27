#pragma once

#include <oblo/core/string/string_builder.hpp>
#include <oblo/vulkan/compiler/shader_compiler.hpp>

#include <slang-com-ptr.h>
#include <slang.h>

namespace oblo::vk
{
    class slang_compiler final : public shader_compiler
    {
    public:
        bool init_global_session();
        bool init_shared_global_session(slang::IGlobalSession* globalSession);

        void init(const shader_compiler_config& config) override;

        result preprocess_from_file(allocator& allocator,
            cstring_view path,
            shader_stage stage,
            const shader_preprocessor_options& options) override;

        result compile(result r, const shader_compiler_options& options) override;

    private:
        Slang::ComPtr<slang::IGlobalSession> m_globalSession;
        dynamic_array<string_builder> m_includeDirs;
    };
}
