#include <oblo/vulkan/compiler/slang_compiler.hpp>

#include <oblo/core/allocation_helpers.hpp>
#include <oblo/core/filesystem/file.hpp>
#include <oblo/core/filesystem/filesystem.hpp>
#include <oblo/core/lifetime.hpp>
#include <oblo/core/platform/core.hpp>
#include <oblo/core/platform/file.hpp>
#include <oblo/core/platform/process.hpp>
#include <oblo/core/unreachable.hpp>
#include <oblo/vulkan/compiler/shader_compiler_result.hpp>

namespace oblo::vk
{
    namespace
    {
        cstring_view slang_deduce_stage(shader_stage stage)
        {
            switch (stage)
            {
            case shader_stage::vertex:
                return "vertex";
            case shader_stage::fragment:
                return "fragment";
            case shader_stage::compute:
                return "compute";
            case shader_stage::geometry:
                return "geometry";
            case shader_stage::tessellation_control:
                return "hull";
            case shader_stage::tessellation_evaluation:
                return "domain";
            case shader_stage::mesh:
                return "mesh";
            case shader_stage::task:
                return "amplification";
            case shader_stage::raygen:
                return "raygeneration";
            case shader_stage::intersection:
                return "intersection";
            case shader_stage::any_hit:
                return "anyhit";
            case shader_stage::closest_hit:
                return "closesthit";
            case shader_stage::miss:
                return "miss";
            case shader_stage::callable:
                return "callable";
            default:
                unreachable();
            }
        }

        void normalize_define(string_view raw, string_builder& out)
        {
            out.clear();

            // Trim leading whitespace
            while (!raw.empty() && (raw.front() == ' ' || raw.front() == '\t'))
            {
                raw = raw.substr(1);
            }

            if (raw.empty())
            {
                return;
            }

            const usize spacePos = raw.find(' ');
            const usize eqPos = raw.find('=');

            if (eqPos != string_view::npos || spacePos == string_view::npos)
            {
                out.append(raw);
                return;
            }

            // Convert GLSL-style "NAME VALUE" into Slang-style "NAME=VALUE"
            const string_view name = raw.substr(0, spacePos);
            string_view value = raw.substr(spacePos + 1);

            while (!value.empty() && (value.front() == ' ' || value.front() == '\t'))
            {
                value = value.substr(1);
            }

            out.append(name);

            if (!value.empty())
            {
                out.append('=').append(value);
            }
        }

        void parse_depfile(string_view content, dynamic_array<string_builder>& outFiles)
        {
            // Depfile format (Makefile-escaped): <target>: <dep1> <dep2> ...
            // On Windows, slangc escapes ':' as '\:' and '\' as '\\', e.g. C\:\\path\\file.spv: C\:\\path\\file.slang
            usize colonPos = string_view::npos;

            for (usize i = 0; i < content.size(); ++i)
            {
                if (content[i] == '\\')
                {
                    ++i; // Skip escaped character (e.g. '\:', '\\', '\ ')
                    continue;
                }

                if (content[i] == ':')
                {
                    colonPos = i;
                    break;
                }
            }

            if (colonPos == string_view::npos)
            {
                return;
            }

            const string_view deps = content.substr(colonPos + 1);
            string_builder current;

            const auto flush = [&]
            {
                if (!current.empty())
                {
                    outFiles.emplace_back().append(current);
                    current.clear();
                }
            };

            for (usize i = 0; i < deps.size(); ++i)
            {
                const char c = deps[i];

                if (c == '\\' && i + 1 < deps.size())
                {
                    const char next = deps[i + 1];

                    if (next == ' ' || next == '\t' || next == ':' || next == '\\')
                    {
                        current.append(next);
                        ++i;
                        continue;
                    }

                    if (next == '\n')
                    {
                        flush();
                        ++i;
                        continue;
                    }

                    if (next == '\r' && i + 2 < deps.size() && deps[i + 2] == '\n')
                    {
                        flush();
                        i += 2;
                        continue;
                    }
                }

                if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
                {
                    flush();
                }
                else
                {
                    current.append(c);
                }
            }

            flush();
        }

        struct slangc_compilation final : shader_compiler::result_core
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

            slangc_compilation(allocator& allocator, shader_stage stage, bool enableDebugPrintf) :
                m_allocator{allocator}, m_stage{stage}, m_enableDebugPrintf{enableDebugPrintf}, m_sourcePath{&allocator},
                m_sourceCode{&allocator}, m_defines{&allocator}, m_sourceFiles{&allocator}, m_error{&allocator},
                m_spirv{nullptr, 0, &allocator}
            {
            }

            bool preprocess_from_file(cstring_view path, span<const string_view> defines)
            {
                OBLO_ASSERT(m_state == state::idle);

                m_sourcePath.clear().append(path);
                m_sourceFiles.clear();
                m_sourceFiles.emplace_back(&m_allocator).append(path);

                m_sourceCode.clear();

                if (!filesystem::load_text_file_into_memory(m_sourceCode, m_sourcePath))
                {
                    m_error.clear().format("Failed to read Slang shader file: {}", m_sourcePath);
                    m_state = state::preprocess_failed;
                    return false;
                }

                m_defines.clear();
                m_defines.reserve(defines.size());

                string_builder normalized{&m_allocator};

                for (const string_view def : defines)
                {
                    normalize_define(def, normalized);

                    if (!normalized.empty())
                    {
                        m_defines.emplace_back(&m_allocator).append(normalized);
                    }
                }

                m_state = state::preprocess_complete;
                return true;
            }

            bool compile(const shader_compiler_options& options,
                cstring_view workDir,
                cstring_view slangc,
                span<const string_builder> includeDirs,
                u32 id)
            {
                OBLO_ASSERT(m_state == state::preprocess_complete);

                string_builder spirvFile{&m_allocator};
                spirvFile.append(workDir).append_path_separator().format("{}.spirv", id);

                string_builder depFile{&m_allocator};
                depFile.append(workDir).append_path_separator().format("{}.d", id);

                dynamic_array<cstring_view> args{&m_allocator};
                args.push_back(m_sourcePath);

                string_builder printfModulePath{&m_allocator};
                const string_view printfModuleRel = m_enableDebugPrintf ? "renderer/debug/printf_on.slang"
                                                                        : "renderer/debug/printf_off.slang";

                for (const auto& dir : includeDirs)
                {
                    printfModulePath.clear().append(dir).append_path(printfModuleRel);

                    if (filesystem::exists(printfModulePath).value_or(false))
                    {
                        args.push_back(printfModulePath);
                        break;
                    }
                }

                args.push_back("-target");
                args.push_back("spirv");
                args.push_back("-profile");
                args.push_back("spirv_1_5");
                args.push_back("-capability");
                args.push_back("SPV_KHR_non_semantic_info");
                args.push_back("-emit-spirv-directly");
                args.push_back("-matrix-layout-column-major");
                args.push_back("-fvk-use-gl-layout");
                args.push_back("-stage");
                args.push_back(slang_deduce_stage(m_stage));
                args.push_back("-entry");
                args.push_back("main");
                args.push_back(options.codeOptimization ? "-O3" : "-O0");

                if (options.generateDebugInfo)
                {
                    args.push_back("-g2");
                }

                for (const auto& dir : includeDirs)
                {
                    args.push_back("-I");
                    args.push_back(dir);
                }

                for (const auto& def : m_defines)
                {
                    args.push_back("-D");
                    args.push_back(def);
                }

                args.push_back("-depfile");
                args.push_back(depFile);

                args.push_back("-o");
                args.push_back(spirvFile);

                platform::process slangcProcess;
                platform::file rPipe, wPipe;
                constexpr u32 pipeSize = 1u << 12;

                if (!platform::file::create_pipe(rPipe, wPipe, pipeSize))
                {
                    // Continue without captured output
                }

                if (!slangcProcess.start({
                        .path = slangc,
                        .arguments = args,
                        .outputStream = &wPipe,
                        .errorStream = &wPipe,
                    }))
                {
                    m_error.clear()
                        .format("Failed to execute {} ", slangc)
                        .join(args.begin(), args.end(), " ", "\"{}\"");

                    m_state = state::compilation_failed;
                    return false;
                }

                m_error.clear();
                wPipe.close();

                for (char readBuffer[pipeSize];;)
                {
                    const bool processDone = slangcProcess.is_done();
                    const auto res = rPipe.read(readBuffer, pipeSize);

                    if (!res)
                    {
                        break;
                    }

                    if (const auto bytes = *res; bytes > 0)
                    {
                        m_error.append(string_view{readBuffer, bytes});
                    }

                    if (processDone)
                    {
                        break;
                    }
                }

                slangcProcess.wait().assert_value();

                if (const auto exitCode = slangcProcess.get_exit_code().value_or(-1); exitCode != 0)
                {
                    m_state = state::compilation_failed;
                    return false;
                }

                string_builder depContent{&m_allocator};

                if (filesystem::load_text_file_into_memory(depContent, depFile))
                {
                    m_sourceFiles.clear();
                    parse_depfile(depContent.as<string_view>(), m_sourceFiles);

                    if (m_sourceFiles.empty())
                    {
                        m_sourceFiles.emplace_back(&m_allocator).append(m_sourcePath);
                    }
                }

                auto spvData = filesystem::load_binary_file_into_memory(m_spirv.get_deleter().get_allocator(),
                    spirvFile,
                    alignof(u32));

                if (!spvData)
                {
                    m_error.clear().format("A filesystem error occurred while reading spirv from {}", spirvFile);
                    m_state = state::compilation_failed;
                    return false;
                }

                m_spirv = std::move(*spvData);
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
                OBLO_ASSERT(m_spirv.size() % sizeof(u32) == 0);

                const auto n = m_spirv.size() / sizeof(u32);
                return span{start_lifetime_as_array<u32>(m_spirv.data(), n), n};
            }

        private:
            allocator& m_allocator;
            state m_state{state::idle};
            shader_stage m_stage;
            bool m_enableDebugPrintf{};
            string_builder m_sourcePath;
            string_builder m_sourceCode;
            dynamic_array<string_builder> m_defines;
            dynamic_array<string_builder> m_sourceFiles;
            string_builder m_error;
            unique_ptr<byte[]> m_spirv;
        };
    }

    bool slangc_compiler::find_slangc()
    {
        if (platform::read_environment_variable(m_slangcPath, "VULKAN_SDK"))
        {
            m_slangcPath.append_path("Bin").append_path("slangc");

            if constexpr (platform::is_windows())
            {
                m_slangcPath.append(".exe");
            }

            return filesystem::exists(m_slangcPath).value_or(false);
        }

        return false;
    }

    void slangc_compiler::set_work_directory(string_view workDirectory)
    {
        m_workDirectory = workDirectory;
    }

    void slangc_compiler::init(const shader_compiler_config& config)
    {
        m_includeDirs.clear();
        m_includeDirs.reserve(config.includeDirectories.size());

        for (const auto& p : config.includeDirectories)
        {
            m_includeDirs.emplace_back().append(p);
        }
    }

    shader_compiler::result slangc_compiler::preprocess_from_file(
        allocator& allocator, cstring_view path, shader_stage stage, const shader_preprocessor_options& options)
    {
        auto r = allocate_unique<slangc_compilation>(allocator, stage, options.enableDebugPrintf);
        r->preprocess_from_file(path, options.defines);
        return result{std::move(r)};
    }

    shader_compiler::result slangc_compiler::compile(result r, const shader_compiler_options& options)
    {
        get_shader_compiler_result_core_as<slangc_compilation>(r).compile(options,
            m_workDirectory,
            m_slangcPath,
            m_includeDirs,
            ++m_counter);

        return r;
    }
}
