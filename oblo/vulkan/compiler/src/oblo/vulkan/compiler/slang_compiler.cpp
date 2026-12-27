#include <oblo/vulkan/compiler/slang_compiler.hpp>

#include <oblo/core/allocation_helpers.hpp>
#include <oblo/core/filesystem/file.hpp>
#include <oblo/core/filesystem/filesystem.hpp>
#include <oblo/core/lifetime.hpp>
#include <oblo/core/time/clock.hpp>
#include <oblo/core/time/time.hpp>
#include <oblo/core/unreachable.hpp>
#include <oblo/vulkan/compiler/shader_compiler_result.hpp>

#include <cstring>

namespace oblo::vk
{
    namespace
    {
        SlangStage slang_deduce_stage(shader_stage stage)
        {
            switch (stage)
            {
            case shader_stage::vertex:
                return SLANG_STAGE_VERTEX;
            case shader_stage::fragment:
                return SLANG_STAGE_FRAGMENT;
            case shader_stage::compute:
                return SLANG_STAGE_COMPUTE;
            case shader_stage::geometry:
                return SLANG_STAGE_GEOMETRY;
            case shader_stage::tessellation_control:
                return SLANG_STAGE_HULL;
            case shader_stage::tessellation_evaluation:
                return SLANG_STAGE_DOMAIN;
            case shader_stage::mesh:
                return SLANG_STAGE_MESH;
            case shader_stage::task:
                return SLANG_STAGE_AMPLIFICATION;
            case shader_stage::raygen:
                return SLANG_STAGE_RAY_GENERATION;
            case shader_stage::intersection:
                return SLANG_STAGE_INTERSECTION;
            case shader_stage::any_hit:
                return SLANG_STAGE_ANY_HIT;
            case shader_stage::closest_hit:
                return SLANG_STAGE_CLOSEST_HIT;
            case shader_stage::miss:
                return SLANG_STAGE_MISS;
            case shader_stage::callable:
                return SLANG_STAGE_CALLABLE;
            default:
                unreachable();
            }
        }

        struct macro_pair
        {
            string_builder name;
            string_builder value;
        };

        void split_define(string_view raw, string_builder& outName, string_builder& outValue)
        {
            outName.clear();
            outValue.clear();

            while (!raw.empty() && (raw.front() == ' ' || raw.front() == '\t'))
            {
                raw = raw.substr(1);
            }

            if (raw.empty())
            {
                return;
            }

            const usize eqPos = raw.find('=');
            const usize spacePos = raw.find(' ');

            usize splitPos = string_view::npos;

            if (eqPos != string_view::npos && (spacePos == string_view::npos || eqPos < spacePos))
            {
                splitPos = eqPos;
            }
            else if (spacePos != string_view::npos)
            {
                splitPos = spacePos;
            }

            if (splitPos == string_view::npos)
            {
                outName.append(raw);
                return;
            }

            outName.append(raw.substr(0, splitPos));
            string_view value = raw.substr(splitPos + 1);

            while (!value.empty() && (value.front() == ' ' || value.front() == '\t'))
            {
                value = value.substr(1);
            }

            outValue.append(value);
        }

        void append_diagnostics(slang::IBlob* blob, string_builder& out)
        {
            if (blob && blob->getBufferSize() > 0)
            {
                const auto* ptr = static_cast<const char*>(blob->getBufferPointer());
                out.append(string_view{ptr, blob->getBufferSize()});
            }
        }

        struct extra_module_pair
        {
            string_builder name;
            string_builder source;
        };

        struct slang_compilation final : shader_compiler::result_core
        {
        public:
            enum class state : u8
            {
                idle,
                preprocess_failed,
                preprocess_complete,
                compilation_failed,
                compilation_complete,
            };

            slang_compilation(allocator& allocator, shader_stage stage) :
                m_allocator{allocator}, m_stage{stage}, m_sourcePath{&allocator}, m_sourceCode{&allocator},
                m_linkConstantsSource{&allocator}, m_linkConstantsModuleName{&allocator}, m_entryPoint{&allocator},
                m_extraModules{&allocator}, m_macros{&allocator}, m_sourceFiles{&allocator}, m_error{&allocator},
                m_spirv{&allocator}
            {
            }

            bool preprocess_from_file(cstring_view path,
                span<const string_view> defines,
                string_view linkConstantsSource,
                string_view linkConstantsModuleName,
                string_view entryPoint,
                span<const shader_source_module> extraModules)
            {
                OBLO_ASSERT(m_state == state::idle);

                m_sourcePath.clear().append(path);
                m_sourceFiles.clear();
                m_sourceFiles.emplace_back(&m_allocator).append(path);

                m_linkConstantsSource.clear().append(linkConstantsSource);
                m_linkConstantsModuleName.clear().append(
                    linkConstantsModuleName.empty() ? string_view{"link_constants"} : linkConstantsModuleName);
                m_entryPoint.clear().append(entryPoint.empty() ? string_view{"main"} : entryPoint);

                m_extraModules.clear();
                m_extraModules.reserve(extraModules.size());

                for (const auto& mod : extraModules)
                {
                    if (!mod.name.empty() && !mod.source.empty())
                    {
                        auto& entry = m_extraModules.emplace_back(extra_module_pair{
                            .name = string_builder{&m_allocator},
                            .source = string_builder{&m_allocator},
                        });
                        entry.name.append(mod.name);
                        entry.source.append(mod.source);
                    }
                }

                m_sourceCode.clear();

                bool loaded = false;

                // Retry briefly to handle transient editor locks / atomic saves on Windows (e.g. VS Code)
                for (int attempt = 0; attempt < 5; ++attempt)
                {
                    if (filesystem::load_text_file_into_memory(m_sourceCode, m_sourcePath))
                    {
                        loaded = true;
                        break;
                    }

                    m_sourceCode.clear();
                    clock::sleep(time::from_milliseconds(5.f));
                }

                if (!loaded)
                {
                    m_error.clear().format("Failed to read Slang shader file: {}", m_sourcePath);
                    m_state = state::preprocess_failed;
                    return false;
                }

                m_macros.clear();
                m_macros.reserve(defines.size());

                string_builder name{&m_allocator};
                string_builder value{&m_allocator};

                for (const string_view def : defines)
                {
                    split_define(def, name, value);

                    if (!name.empty())
                    {
                        auto& pair = m_macros.emplace_back(macro_pair{
                            .name = string_builder{&m_allocator},
                            .value = string_builder{&m_allocator},
                        });
                        pair.name.append(name);
                        pair.value.append(value);
                    }
                }

                m_state = state::preprocess_complete;
                return true;
            }

            bool compile(slang::IGlobalSession& globalSession,
                const shader_compiler_options& options,
                span<const string_builder> includeDirs)
            {
                OBLO_ASSERT(m_state == state::preprocess_complete);

                m_error.clear();

                const SlangOptimizationLevel optLevel =
                    options.codeOptimization ? SLANG_OPTIMIZATION_LEVEL_MAXIMAL : SLANG_OPTIMIZATION_LEVEL_DEFAULT;
                const SlangDebugInfoLevel debugLevel =
                    options.generateDebugInfo ? SLANG_DEBUG_INFO_LEVEL_STANDARD : SLANG_DEBUG_INFO_LEVEL_NONE;

                const auto nonSemanticCap = globalSession.findCapability("SPV_KHR_non_semantic_info");

                dynamic_array<slang::CompilerOptionEntry> compilerOptions{&m_allocator};
                compilerOptions.push_back({
                    .name = slang::CompilerOptionName::Optimization,
                    .value = {.kind = slang::CompilerOptionValueKind::Int, .intValue0 = static_cast<i32>(optLevel)},
                });
                compilerOptions.push_back({
                    .name = slang::CompilerOptionName::DebugInformation,
                    .value = {.kind = slang::CompilerOptionValueKind::Int, .intValue0 = static_cast<i32>(debugLevel)},
                });
                compilerOptions.push_back({
                    .name = slang::CompilerOptionName::EmitSpirvDirectly,
                    .value = {.kind = slang::CompilerOptionValueKind::Int, .intValue0 = 1},
                });
                compilerOptions.push_back({
                    .name = slang::CompilerOptionName::MatrixLayoutColumn,
                    .value = {.kind = slang::CompilerOptionValueKind::Int, .intValue0 = 1},
                });
                compilerOptions.push_back({
                    .name = slang::CompilerOptionName::VulkanUseGLLayout,
                    .value = {.kind = slang::CompilerOptionValueKind::Int, .intValue0 = 1},
                });

                if (options.allowNonSemanticInfo && nonSemanticCap != SLANG_CAPABILITY_UNKNOWN)
                {
                    compilerOptions.push_back({
                        .name = slang::CompilerOptionName::Capability,
                        .value = {.kind = slang::CompilerOptionValueKind::Int, .intValue0 = nonSemanticCap},
                    });
                }

                slang::TargetDesc targetDesc{};
                targetDesc.format = SLANG_SPIRV;
                targetDesc.profile = globalSession.findProfile("spirv_1_5");
                targetDesc.compilerOptionEntries = compilerOptions.data();
                targetDesc.compilerOptionEntryCount = u32(compilerOptions.size());

                dynamic_array<const char*> searchPaths{&m_allocator};
                searchPaths.reserve(includeDirs.size());

                for (const auto& dir : includeDirs)
                {
                    searchPaths.push_back(dir.c_str());
                }

                dynamic_array<slang::PreprocessorMacroDesc> macroDescs{&m_allocator};
                macroDescs.reserve(m_macros.size());

                for (const auto& macro : m_macros)
                {
                    macroDescs.push_back({
                        .name = macro.name.c_str(),
                        .value = macro.value.c_str(),
                    });
                }

                slang::SessionDesc sessionDesc{};
                sessionDesc.targets = &targetDesc;
                sessionDesc.targetCount = 1;
                sessionDesc.searchPaths = searchPaths.data();
                sessionDesc.searchPathCount = SlangInt(searchPaths.size());
                sessionDesc.preprocessorMacros = macroDescs.data();
                sessionDesc.preprocessorMacroCount = SlangInt(macroDescs.size());
                sessionDesc.compilerOptionEntries = compilerOptions.data();
                sessionDesc.compilerOptionEntryCount = u32(compilerOptions.size());

                Slang::ComPtr<slang::ISession> session;

                if (SLANG_FAILED(globalSession.createSession(sessionDesc, session.writeRef())))
                {
                    m_error.append("Failed to create Slang compilation session");
                    m_state = state::compilation_failed;
                    return false;
                }

                Slang::ComPtr<slang::IBlob> diagnostics;

                slang::IModule* configModule = nullptr;
                string_builder syntheticPath{&m_allocator};

                if (!m_linkConstantsSource.empty())
                {
                    syntheticPath.format("{}.slang", m_linkConstantsModuleName);
                    configModule = session->loadModuleFromSourceString(m_linkConstantsModuleName.c_str(),
                        syntheticPath.c_str(),
                        m_linkConstantsSource.c_str(),
                        diagnostics.writeRef());
                    append_diagnostics(diagnostics.get(), m_error);

                    if (!configModule)
                    {
                        m_state = state::compilation_failed;
                        return false;
                    }
                }

                dynamic_array<slang::IModule*> extraLoadedModules{&m_allocator};
                dynamic_array<string_builder> syntheticExtraPaths{&m_allocator};
                extraLoadedModules.reserve(m_extraModules.size());
                syntheticExtraPaths.reserve(m_extraModules.size());

                for (const auto& mod : m_extraModules)
                {
                    diagnostics = nullptr;
                    auto& modPath = syntheticExtraPaths.emplace_back(&m_allocator);
                    modPath.format("{}.slang", mod.name);

                    slang::IModule* const extraMod = session->loadModuleFromSourceString(mod.name.c_str(),
                        modPath.c_str(),
                        mod.source.c_str(),
                        diagnostics.writeRef());
                    append_diagnostics(diagnostics.get(), m_error);

                    if (!extraMod)
                    {
                        m_state = state::compilation_failed;
                        return false;
                    }

                    extraLoadedModules.push_back(extraMod);
                }

                diagnostics = nullptr;

                string_builder moduleName{&m_allocator};
                moduleName.append(filesystem::stem(m_sourcePath));

                slang::IModule* const shaderModule = session->loadModuleFromSourceString(moduleName.c_str(),
                    m_sourcePath.c_str(),
                    m_sourceCode.c_str(),
                    diagnostics.writeRef());
                append_diagnostics(diagnostics.get(), m_error);

                if (!shaderModule)
                {
                    m_state = state::compilation_failed;
                    return false;
                }

                // Collect all file dependencies (main file + imported Slang modules + included HLSL headers)
                m_sourceFiles.clear();
                m_sourceFiles.emplace_back(&m_allocator).append(m_sourcePath);

                const SlangInt32 depCount = shaderModule->getDependencyFileCount();

                for (SlangInt32 i = 0; i < depCount; ++i)
                {
                    const char* const depPath = shaderModule->getDependencyFilePath(i);

                    if (!depPath || depPath[0] == '\0')
                    {
                        continue;
                    }

                    const string_view depView{depPath};

                    // Skip synthetic in-memory modules
                    if ((!syntheticPath.empty() && depView == syntheticPath.as<string_view>()) ||
                        depView == m_sourcePath.as<string_view>())
                    {
                        continue;
                    }

                    bool isSyntheticExtra = false;

                    for (const auto& extraPath : syntheticExtraPaths)
                    {
                        if (depView == extraPath.as<string_view>())
                        {
                            isSyntheticExtra = true;
                            break;
                        }
                    }

                    if (isSyntheticExtra)
                    {
                        continue;
                    }

                    m_sourceFiles.emplace_back(&m_allocator).append(depView);
                }

                diagnostics = nullptr;
                Slang::ComPtr<slang::IEntryPoint> entryPoint;

                if (SLANG_FAILED(shaderModule->findAndCheckEntryPoint(m_entryPoint.c_str(),
                        slang_deduce_stage(m_stage),
                        entryPoint.writeRef(),
                        diagnostics.writeRef())))
                {
                    append_diagnostics(diagnostics.get(), m_error);
                    m_state = state::compilation_failed;
                    return false;
                }

                append_diagnostics(diagnostics.get(), m_error);

                dynamic_array<slang::IComponentType*> components{&m_allocator};
                components.push_back(shaderModule);
                components.push_back(entryPoint.get());

                if (configModule)
                {
                    components.push_back(configModule);
                }

                for (slang::IModule* extraMod : extraLoadedModules)
                {
                    components.push_back(extraMod);
                }

                diagnostics = nullptr;
                Slang::ComPtr<slang::IComponentType> composedProgram;

                if (SLANG_FAILED(session->createCompositeComponentType(components.data(),
                        SlangInt(components.size()),
                        composedProgram.writeRef(),
                        diagnostics.writeRef())))
                {
                    append_diagnostics(diagnostics.get(), m_error);
                    m_state = state::compilation_failed;
                    return false;
                }

                append_diagnostics(diagnostics.get(), m_error);

                diagnostics = nullptr;
                Slang::ComPtr<slang::IComponentType> linkedProgram;

                if (SLANG_FAILED(composedProgram->link(linkedProgram.writeRef(), diagnostics.writeRef())))
                {
                    append_diagnostics(diagnostics.get(), m_error);
                    m_state = state::compilation_failed;
                    return false;
                }

                append_diagnostics(diagnostics.get(), m_error);

                diagnostics = nullptr;
                Slang::ComPtr<slang::IBlob> spirvBlob;

                if (SLANG_FAILED(linkedProgram->getEntryPointCode(0, 0, spirvBlob.writeRef(), diagnostics.writeRef())))
                {
                    append_diagnostics(diagnostics.get(), m_error);
                    m_state = state::compilation_failed;
                    return false;
                }

                append_diagnostics(diagnostics.get(), m_error);

                const usize spvBytes = spirvBlob->getBufferSize();

                if (spvBytes == 0 || (spvBytes % sizeof(u32)) != 0)
                {
                    m_error.append("Slang produced an empty or unaligned SPIR-V binary");
                    m_state = state::compilation_failed;
                    return false;
                }

                m_spirv.resize(spvBytes / sizeof(u32));
                std::memcpy(m_spirv.data(), spirvBlob->getBufferPointer(), spvBytes);
                m_state = state::compilation_complete;
                return true;
            }

            bool has_errors() override
            {
                return m_state == state::preprocess_failed || m_state == state::compilation_failed;
            }

            string_view get_error_message() override
            {
                return m_error.as<string_view>();
            }

            string_view get_source_code() override
            {
                OBLO_ASSERT(m_state >= state::preprocess_complete);
                return m_sourceCode.as<string_view>();
            }

            void get_source_files(deque<string_view>& sourceFiles) override
            {
                for (const auto& f : m_sourceFiles)
                {
                    sourceFiles.emplace_back(f.as<string_view>());
                }
            }

            span<const u32> get_spirv() override
            {
                OBLO_ASSERT(m_state == state::compilation_complete);
                return m_spirv;
            }

        private:
            allocator& m_allocator;
            state m_state{state::idle};
            shader_stage m_stage;
            string_builder m_sourcePath;
            string_builder m_sourceCode;
            string_builder m_linkConstantsSource;
            string_builder m_linkConstantsModuleName;
            string_builder m_entryPoint;
            dynamic_array<extra_module_pair> m_extraModules;
            dynamic_array<macro_pair> m_macros;
            dynamic_array<string_builder> m_sourceFiles;
            string_builder m_error;
            dynamic_array<u32> m_spirv;
        };
    }

    bool slang_compiler::init_global_session()
    {
        return SLANG_SUCCEEDED(slang::createGlobalSession(m_globalSession.writeRef()));
    }

    bool slang_compiler::init_shared_global_session(slang::IGlobalSession* globalSession)
    {
        if (!globalSession)
        {
            return false;
        }

        m_globalSession = globalSession;
        return true;
    }

    void slang_compiler::init(const shader_compiler_config& config)
    {
        m_includeDirs.clear();
        m_includeDirs.reserve(config.includeDirectories.size());

        for (const auto& p : config.includeDirectories)
        {
            m_includeDirs.emplace_back().append(p);
        }
    }

    shader_compiler::result slang_compiler::preprocess_from_file(
        allocator& allocator, cstring_view path, shader_stage stage, const shader_preprocessor_options& options)
    {
        auto r = allocate_unique<slang_compilation>(allocator, stage);
        r->preprocess_from_file(path,
            options.defines,
            options.linkConstantsSource,
            options.linkConstantsModuleName,
            options.entryPoint,
            options.extraModules);
        return result{std::move(r)};
    }

    shader_compiler::result slang_compiler::compile(result r, const shader_compiler_options& options)
    {
        get_shader_compiler_result_core_as<slang_compilation>(r).compile(*m_globalSession, options, m_includeDirs);
        return r;
    }
}
