#include <oblo/vulkan/compiler/compiler_module.hpp>

#include <oblo/core/filesystem/filesystem.hpp>
#include <oblo/vulkan/compiler/glsl_compiler.hpp>
#include <oblo/vulkan/compiler/slang_compiler.hpp>

#include <glslang/Public/ShaderLang.h>
#include <slang.h>

namespace oblo::vk
{
    bool compiler_module::startup(const module_initializer&)
    {
        if (!glslang::InitializeProcess())
        {
            return false;
        }

        slang::IGlobalSession* session = nullptr;
        if (SLANG_SUCCEEDED(slang::createGlobalSession(&session)))
        {
            m_slangGlobalSession = session;
        }

        return true;
    }

    void compiler_module::shutdown()
    {
        if (m_slangGlobalSession)
        {
            static_cast<slang::IGlobalSession*>(m_slangGlobalSession)->release();
            m_slangGlobalSession = nullptr;
        }

        glslang::FinalizeProcess();
    }

    bool compiler_module::finalize()
    {
        return true;
    }

    unique_ptr<shader_compiler> compiler_module::make_glslc_compiler(cstring_view workDir) const
    {
        glslc_compiler glslc;

        if (glslc.find_glslc())
        {
            filesystem::create_directories(workDir).assert_value();
            glslc.set_work_directory(workDir);
            return allocate_unique<glslc_compiler>(std::move(glslc));
        }

        return nullptr;
    }

    unique_ptr<shader_compiler> compiler_module::make_glslang_compiler() const
    {
        return allocate_unique<glslang_compiler>();
    }

    unique_ptr<shader_compiler> compiler_module::make_slang_compiler() const
    {
        if (!m_slangGlobalSession)
        {
            return nullptr;
        }

        auto slang = allocate_unique<slang_compiler>();

        if (slang->init_shared_global_session(static_cast<slang::IGlobalSession*>(m_slangGlobalSession)))
        {
            return slang;
        }

        return nullptr;
    }
}