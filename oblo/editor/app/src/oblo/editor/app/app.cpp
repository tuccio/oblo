#include "app.hpp"

#include <oblo/app/graphics_app.hpp>
#include <oblo/asset/asset_meta.hpp>
#include <oblo/asset/asset_registry.hpp>
#include <oblo/asset/descriptors/asset_repository_descriptor.hpp>
#include <oblo/asset/importers/importers_module.hpp>
#include <oblo/asset/providers/native_asset_provider.hpp>
#include <oblo/asset/utility/registration.hpp>
#include <oblo/core/filesystem/file.hpp>
#include <oblo/core/filesystem/filesystem.hpp>
#include <oblo/core/formatters/uuid_formatter.hpp>
#include <oblo/core/platform/core.hpp>
#include <oblo/core/service_registry.hpp>
#include <oblo/core/time/time.hpp>
#include <oblo/core/uuid.hpp>
#include <oblo/editor/editor_module.hpp>
#include <oblo/editor/providers/module_repository_provider.hpp>
#include <oblo/editor/providers/service_provider.hpp>
#include <oblo/editor/services/asset_editor_manager.hpp>
#include <oblo/editor/services/component_factory.hpp>
#include <oblo/editor/services/editor_directories.hpp>
#include <oblo/editor/services/editor_state.hpp>
#include <oblo/editor/services/incremental_id_pool.hpp>
#include <oblo/editor/services/log_queue.hpp>
#include <oblo/editor/services/registered_commands.hpp>
#include <oblo/editor/services/shortcut_registry.hpp>
#include <oblo/editor/services/update_dispatcher.hpp>
#include <oblo/editor/ui/ui_shell.hpp>
#include <oblo/editor/ui/ui_window_host.hpp>
#include <oblo/editor/window_manager.hpp>
#include <oblo/editor/windows/asset_browser.hpp>
#include <oblo/editor/windows/console_window.hpp>
#include <oblo/editor/windows/editor_window.hpp>
#include <oblo/input/input_queue.hpp>
#include <oblo/log/log.hpp>
#include <oblo/log/log_module.hpp>
#include <oblo/log/sinks/file_sink.hpp>
#include <oblo/log/sinks/linux_debug_sink.hpp>
#ifdef _WIN32
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <windows.h>
#endif

#include <oblo/log/sinks/win32_debug_sink.hpp>
#include <oblo/modules/module_initializer.hpp>
#include <oblo/modules/module_manager.hpp>
#include <oblo/modules/utility/provider_service.hpp>
#include <oblo/options/options_module.hpp>
#include <oblo/options/options_provider.hpp>
#include <oblo/project/project.hpp>
#include <oblo/properties/serialization/data_document.hpp>
#include <oblo/properties/serialization/json.hpp>
#include <oblo/reflection/reflection_module.hpp>
#include <oblo/resource/resource_ptr.hpp>
#include <oblo/resource/resource_registry.hpp>
#include <oblo/resource/utility/registration.hpp>
#include <oblo/runtime/runtime_module.hpp>
#include <oblo/runtime/runtime_registry.hpp>
#include <oblo/scene/resources/texture.hpp>
#include <oblo/scene/scene_editor_module.hpp>
#include <oblo/thread/job_manager.hpp>
#include <oblo/trace/profile.hpp>
#include <oblo/ui/renderer/ui_layout_graph.hpp>
#include <oblo/vulkan/vulkan_engine_module.hpp>

#include <module_loader_asset.gen.hpp>
#include <module_loader_editor.gen.hpp>

namespace oblo::editor
{
    namespace
    {
        class editor_log_sink final : public log::log_sink
        {
        public:
            void sink(log::severity severity, time timestamp, cstring_view message) override
            {
                m_logQueue.push(severity, m_baseTime - timestamp, message);
            }

            void set_base_time(time baseTime)
            {
                m_baseTime = baseTime;
            }

            log_queue& get_log_queue()
            {
                return m_logQueue;
            }

        private:
            log_queue m_logQueue;
            time m_baseTime{};
        };

        log_queue* init_log(time bootTime, string_view workDir)
        {
            auto& mm = module_manager::get();

            auto* const logModule = mm.load<oblo::log::log_module>();

            {
                auto fileSink = allocate_unique<log::file_sink>(stderr);
                fileSink->set_base_time(bootTime);
                logModule->add_sink(std::move(fileSink));
            }

#ifdef _WIN32
            {
                auto win32Sink = allocate_unique<log::win32_debug_sink>();
                win32Sink->set_base_time(bootTime);
                logModule->add_sink(std::move(win32Sink));
            }
#elif defined(__linux__)
            {
                auto linuxSink = allocate_unique<log::linux_debug_sink>();
                linuxSink->set_base_time(bootTime);
                logModule->add_sink(std::move(linuxSink));
            }
#endif

            {
                string_builder logPath;
                logPath.assign(workDir);
                logPath.append_path("logs");

                (void) filesystem::create_directories(logPath.view());

                logPath.append_path("oblo.editor.log");
                filesystem::file_ptr file{filesystem::open_file(logPath, "w")};

                if (file)
                {
                    auto fileSink = allocate_unique<log::file_sink>(std::move(file));
                    fileSink->set_base_time(bootTime);
                    logModule->add_sink(std::move(fileSink));
                }
            }

            auto logSink = allocate_unique<editor_log_sink>();
            logSink->set_base_time(bootTime);
            auto& queue = logSink->get_log_queue();
            logModule->add_sink(std::move(logSink));

            return &queue;
        }

        class options_layer_helper final : public options_layer_provider
        {
            static constexpr uuid layer_uuid = "dc217469-e387-48cf-ad5a-7b6cd4a8b1fc"_uuid;

        public:
            void init()
            {
                auto& mm = module_manager::get();

                auto* const options = mm.find<options_module>();

                auto& optionsManager = options->manager();

                m_layer = optionsManager.find_layer(layer_uuid);
                m_changeId = optionsManager.get_change_id(m_layer);
                m_options = &optionsManager;
            }

            void refresh_change_id()
            {
                m_changeId = m_options->get_change_id(m_layer);
            }

            void save()
            {
                data_document doc;
                doc.init();

                m_options->store_layer(doc, doc.get_root(), m_layer);

                string_builder optionsDir;
                filesystem::parent_path(m_optionsFilePath, optionsDir);

                filesystem::create_directories(optionsDir.as<string_view>()).assert_value();

                if (!json::write(doc, m_optionsFilePath))
                {
                    log::error("Failed to write editor options to {}", m_optionsFilePath);
                }
            }

            void update()
            {
                if (const auto changeId = m_options->get_change_id(m_layer); changeId != m_changeId)
                {
                    save();
                    m_changeId = changeId;
                }
            }

            void set_options_file_path(string_view optionsFilePath)
            {
                m_optionsFilePath = optionsFilePath;
            }

        private:
            void fetch(deque<options_layer_provider_descriptor>& out) const override
            {
                out.push_back({
                    .layer = {.id = layer_uuid},
                    .load =
                        [](data_document& doc, any& userdata)
                    {
                        const string* const filePath = userdata.as<string>();

                        if (!filePath)
                        {
                            OBLO_ASSERT(false);
                            return false;
                        }

                        if (!json::read(doc, *filePath))
                        {
                            log::error("Failed to read editor options from {}", *filePath);
                            return false;
                        }

                        return true;
                    },
                    .userdata = any{m_optionsFilePath},
                });
            }

        private:
            options_manager* m_options{};
            h32<options_layer> m_layer{};
            u32 m_changeId{};
            string m_optionsFilePath;
        };

        class editor_app_module final : public module_interface
        {
        public:
            bool startup(const module_initializer& initializer) override
            {
                auto& mm = module_manager::get();

                mm.load<options_module>();
                mm.load<runtime_module>();
                mm.load<reflection::reflection_module>();
                mm.load<importers::importers_module>();
                mm.load<editor_module>();
                mm.load<scene_editor_module>();

                initializer.services->add<options_layer_provider>().externally_owned(&m_editorOptions);

                constexpr auto addRepositories = [](deque<module_repository_descriptor>& outRepositories)
                {
                    outRepositories.push_back({
                        .name = "oblo",
                        .assetsDirectory = "./data/oblo/assets",
                        .sourcesDirectory = "./data/oblo/sources",
                        .flags = asset_repository_flags::omit_import_source_path |
                            asset_repository_flags::wait_until_processed,
                    });
                };

                initializer.services->add<lambda_module_repository_provider<decltype(addRepositories)>>()
                    .as<module_repository_provider>()
                    .unique();

                gen::load_modules_asset();
                gen::load_modules_editor();

                return true;
            }

            void shutdown() override {}

            bool finalize() override
            {
                m_editorOptions.init();
                m_editorOptions.refresh_change_id();
                return true;
            }

            void update()
            {
                m_editorOptions.update();
            }

            void configure_project(string_view projectDir, project project)
            {
                m_projectDir = projectDir;
                m_project = std::move(project);

                string_builder projectOptionsDir;
                projectOptionsDir.assign(m_projectDir).append_path("options").append_path("oblo.editor.json");

                m_editorOptions.set_options_file_path(projectOptionsDir.view());
            }

            const project& get_project() const
            {
                return m_project;
            }

            cstring_view get_project_directory() const
            {
                return m_projectDir;
            }

        private:
            options_layer_helper m_editorOptions;
            project m_project;
            string_builder m_projectDir;
        };

        consteval bool can_hotreload()
        {
#ifdef OBLO_ENABLE_HOTRELOADING
            return true;
#else
            return false;
#endif
        }

        constexpr module_manager_config make_module_manager_config()
        {
            module_manager_config cfg{
                .hotReloading = can_hotreload(),
            };

            return cfg;
        }
    }

    struct app::impl
    {
        run_config m_runConfig;
        module_manager m_moduleManager{make_module_manager_config()};
        log_queue* m_logQueue{};
        job_manager m_jobManager;
        window_manager m_windowManager;
        asset_registry m_assetRegistry;
        editor_app_module* m_editorModule{};
        vk::vulkan_engine_module* m_vkEngine{};
        asset_editor_manager* m_assetEditors{};
        input_queue m_inputQueue;
        runtime_registry m_runtimeRegistry;
        update_dispatcher m_updateDispatcher;
        editor_state m_editorState;
        string_builder m_editorStatePath;
        editor_window* m_mainWindow{};

        expected<> init(const run_config& cfg);
        expected<> startup();
        void startup_ui(ui_shell& uiShell);
        void shutdown_ui(ui_shell& uiShell, const char* layoutPath);
        void update_runtime();
        void update_registries();
        void update_ui();
        void shutdown();
    };

    app::app() = default;

    app::~app()
    {
        shutdown();
    }

    expected<> app::init(const run_config& cfg)
    {
        m_impl = allocate_unique<impl>();

        const expected e = m_impl->init(cfg);

        if (!e)
        {
            m_impl->shutdown();
            m_impl.reset();
            return e;
        }

        return m_impl->startup();
    }

    void app::shutdown()
    {
        if (m_impl)
        {
            m_impl->shutdown();
            m_impl.reset();
        }
    }

    namespace
    {
        void setup_icon(const resource_registry& registry, graphics_window& window)
        {
            constexpr resource_ref<texture> icon{"65b8f408-03c2-9718-fc50-e947873c856d"_uuid};

            const resource_ptr ptr = registry.get_resource(icon);
            OBLO_ASSERT(ptr);

            if (ptr)
            {
                ptr.load_sync();

                const auto& desc = ptr->get_description();
                span<const byte> data = ptr->get_data(0, 0, 0);

                OBLO_ASSERT(desc.vkFormat == texture_format::r8g8b8a8_unorm);

                window.set_icon(desc.width, desc.height, data);
            }
        }
    }

    void app::run()
    {
        graphics_app app;

        if (!app.init({
                .title = "oblo",
                .style = window_style::app,
                .isHidden = true,
                .isMaximized = true,
                .isBorderless = true,
            }))
        {
            return;
        }

        // Before accessing any resource (run a first update to make sure they are available)
        m_impl->update_registries();

        struct graphics_native_window final : ui_native_window
        {
            struct hit_tester
            {
                const graphics_window* window{};
                f32 titleBarHeight{};
                f32 rightButtonsWidth{};

                hit_test_result operator()(const vec2u& p) const
                {
                    const vec2u size = window->get_size();
                    const f32 scale = window->get_dpi_scale();

                    if (!window->is_maximized())
                    {
                        const u32 border = u32(6.f * scale);
                        const bool left = p.x < border;
                        const bool right = p.x + border >= size.x;
                        const bool top = p.y < border;
                        const bool bottom = p.y + border >= size.y;

                        if (top && left)
                        {
                            return hit_test_result::resize_top_left;
                        }
                        if (top && right)
                        {
                            return hit_test_result::resize_top_right;
                        }
                        if (bottom && left)
                        {
                            return hit_test_result::resize_bottom_left;
                        }
                        if (bottom && right)
                        {
                            return hit_test_result::resize_bottom_right;
                        }
                        if (left)
                        {
                            return hit_test_result::resize_left;
                        }
                        if (right)
                        {
                            return hit_test_result::resize_right;
                        }
                        if (top)
                        {
                            return hit_test_result::resize_top;
                        }
                        if (bottom)
                        {
                            return hit_test_result::resize_bottom;
                        }
                    }

                    const u32 titleBarH = u32(titleBarHeight * scale);
                    const u32 buttonsW = u32(rightButtonsWidth * scale);
                    if (p.y < titleBarH && p.x + buttonsW < size.x)
                    {
                        return hit_test_result::draggable;
                    }

                    return hit_test_result::normal;
                }
            };

            explicit graphics_native_window(graphics_window* nonOwning) : m_window{nonOwning} {}
            graphics_native_window() : m_window{&m_owned} {}

            void destroy() override
            {
                if (m_window == &m_owned)
                {
                    m_owned.set_custom_hit_test({});
                    m_owned.destroy();
                }
            }
            bool is_open() const override
            {
                return m_window->is_open();
            }
            bool is_ready() const override
            {
                return m_window->is_ready();
            }
            bool is_minimized() const override
            {
                return m_window->is_minimized();
            }
            bool is_maximized() const override
            {
                return m_window->is_maximized();
            }
            bool is_moving() const override
            {
                return m_window->is_moving();
            }
            bool consume_finished_moving() override
            {
                return m_window->consume_finished_moving();
            }
            void minimize() override
            {
                m_window->minimize();
            }
            void maximize() override
            {
                m_window->maximize();
            }
            void restore() override
            {
                m_window->restore();
            }
            void bring_to_front() override
            {
                m_window->bring_to_front();
            }
            vec2u get_size() const override
            {
                return m_window->get_size();
            }
            f32 get_dpi_scale() const override
            {
                return m_window->get_dpi_scale();
            }
            vec2i client_to_screen(vec2i clientPos) const override
            {
                return m_window->client_to_screen(clientPos);
            }
            vec2i screen_to_client(vec2i screenPos) const override
            {
                return m_window->screen_to_client(screenPos);
            }
            void set_input_queue(input_queue* queue) override
            {
                m_window->set_input_queue(queue);
            }
            void set_output(h32<frame_graph_subgraph> sg, string_view output) override
            {
                m_window->set_output(sg, output);
            }
            void set_modal_loop_callback(function_ref<void()> fn) override
            {
                m_window->set_modal_loop_callback(fn);
            }

            hit_tester m_hitTester{};
            graphics_window m_owned;
            graphics_window* m_window{};
        };

        struct graphics_window_host final : ui_window_host
        {
            explicit graphics_window_host(graphics_window& mainWin) : m_main{&mainWin} {}

            ui_native_window* get_main_window() override
            {
                return &m_main;
            }

            unique_ptr<ui_native_window> create_window(
                cstring_view title, vec2i screenPos, vec2u size, f32 titleBarHeight, f32 rightButtonsWidth) override
            {
                const u32 tbH = max(1u, u32(titleBarHeight * m_main.get_dpi_scale()));
                graphics_window::clamp_to_visible_monitor(screenPos, size, tbH, m_main.client_to_screen({0, 0}));

                auto win = allocate_unique<graphics_native_window>();
                const graphics_window_initializer init{
                    .title = title,
                    .windowWidth = size.x,
                    .windowHeight = size.y,
                    .windowX = screenPos.x,
                    .windowY = screenPos.y,
                    .style = window_style::app,
                    .hasPosition = true,
                    .isHidden = false,
                    .isMaximized = false,
                    .isBorderless = true,
                };

                if (!win->m_owned.create(init) || !win->m_owned.initialize_graphics())
                {
                    win->m_owned.destroy();
                    return nullptr;
                }

                win->m_hitTester = {&win->m_owned, titleBarHeight, rightButtonsWidth};
                win->m_owned.set_custom_hit_test(win->m_hitTester);
                return win;
            }

            vec2i get_cursor_screen_position() const override
            {
                return graphics_window::get_cursor_screen_position();
            }

            graphics_native_window m_main;
        };

        graphics_window_host windowHost{app.get_main_window()};

        ui_shell uiShell;
        auto& frameGraph = m_impl->m_vkEngine->get_frame_graph();
        if (!uiShell.init(frameGraph, &windowHost))
        {
            return;
        }

#ifdef _WIN32
        dynamic_array<char> clipboardScratch;
        uiShell.set_clipboard_callbacks({
            .get = [](void* user) -> string_view
            {
                auto& scratch = *static_cast<dynamic_array<char>*>(user);
                scratch.clear();
                if (!OpenClipboard(nullptr))
                {
                    return {};
                }
                HANDLE data = GetClipboardData(CF_UNICODETEXT);
                if (data)
                {
                    if (const auto* wstr = static_cast<const wchar_t*>(GlobalLock(data)))
                    {
                        const int needed = WideCharToMultiByte(CP_UTF8, 0, wstr, -1, nullptr, 0, nullptr, nullptr);
                        if (needed > 1)
                        {
                            scratch.resize(usize(needed - 1));
                            WideCharToMultiByte(CP_UTF8, 0, wstr, -1, scratch.data(), needed - 1, nullptr, nullptr);
                        }
                        GlobalUnlock(data);
                    }
                }
                CloseClipboard();
                return {scratch.data(), scratch.size()};
            },
            .set =
                [](void*, string_view text)
            {
                if (!OpenClipboard(nullptr))
                {
                    return;
                }
                EmptyClipboard();
                const int wlen =
                    text.empty() ? 1 : MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0) + 1;
                if (wlen > 0)
                {
                    if (HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, usize(wlen) * sizeof(wchar_t)))
                    {
                        if (auto* dst = static_cast<wchar_t*>(GlobalLock(mem)))
                        {
                            if (!text.empty())
                            {
                                MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), dst, wlen - 1);
                            }
                            dst[wlen - 1] = L'\0';
                            GlobalUnlock(mem);
                            if (!SetClipboardData(CF_UNICODETEXT, mem))
                            {
                                GlobalFree(mem);
                            }
                        }
                        else
                        {
                            GlobalFree(mem);
                        }
                    }
                }
                CloseClipboard();
            },
            .user = &clipboardScratch,
        });
#endif

        string_builder layoutPath;
        layoutPath.assign(m_impl->m_runConfig.appDir).append_path("ui");
        (void) filesystem::create_directories(layoutPath.view());
        layoutPath.append_path("editor.layout");
        uiShell.load_layout_from_file(layoutPath.c_str());

        app.set_output(uiShell.get_subgraph(), ui_layout_view::OutLayoutImage);

        m_impl->startup_ui(uiShell);

        auto& mainWindow = app.get_main_window();

        setup_icon(m_impl->m_runtimeRegistry.get_resource_registry(), mainWindow);

        // We pass this function by reference to main window, so it needs to live on the stack together with the app.
        auto hitTest = [this, &mainWindow](const vec2u& position)
        {
            const f32 dpiScale = mainWindow.get_dpi_scale();
            const u32 borderSize = u32(2.f * dpiScale);
            hit_test_result r = hit_test_result::normal;

            const vec2u logicalPos{
                u32(f32(position.x) / dpiScale),
                u32(f32(position.y) / dpiScale),
            };

            if (m_impl->m_mainWindow->is_maximize_button(logicalPos))
            {
                return hit_test_result::maximize_button;
            }

            const bool isMaximized = mainWindow.is_maximized();
            const auto [w, h] = mainWindow.get_size();

            if (!isMaximized)
            {
                const bool onLeft = position.x <= u32(borderSize);
                const bool onRight = w > u32(borderSize) && position.x >= w - u32(borderSize);
                const bool onTop = position.y <= u32(borderSize);
                const bool onBottom = h > u32(borderSize) && position.y >= h - u32(borderSize);

                if (onLeft && onTop)
                {
                    r = hit_test_result::resize_top_left;
                }
                else if (onRight && onTop)
                {
                    r = hit_test_result::resize_top_right;
                }
                else if (onLeft && onBottom)
                {
                    r = hit_test_result::resize_bottom_left;
                }
                else if (onRight && onBottom)
                {
                    r = hit_test_result::resize_bottom_right;
                }
                else if (onTop)
                {
                    r = hit_test_result::resize_top;
                }
                else if (onBottom)
                {
                    r = hit_test_result::resize_bottom;
                }
                else if (onLeft)
                {
                    r = hit_test_result::resize_left;
                }
                else if (onRight)
                {
                    r = hit_test_result::resize_right;
                }
                else if (m_impl->m_mainWindow->is_draggable_space(logicalPos))
                {
                    r = hit_test_result::draggable;
                }
            }
            else if (m_impl->m_mainWindow->is_draggable_space(logicalPos))
            {
                r = hit_test_result::draggable;
            }

            return r;
        };

        mainWindow.set_custom_hit_test(hitTest);
        mainWindow.set_hidden(false);

        app.set_input_queue(&m_impl->m_inputQueue);

        time lastFrameTime = clock::now();

        auto renderFrame = [&]()
        {
            const time now = clock::now();
            const time dt = now - lastFrameTime;
            lastFrameTime = now;

            m_impl->m_mainWindow->set_is_maximized(mainWindow.is_maximized());

            if (!app.acquire_images())
            {
                return;
            }

            const auto events = m_impl->m_inputQueue.get_events();
            uiShell.begin_frame(frameGraph, events, dt, mainWindow.get_size(), mainWindow.get_dpi_scale());
            m_impl->update_ui();
            uiShell.end_frame(frameGraph);

#ifdef _WIN32
            {
                static ui::cursor_shape lastCursor = ui::cursor_shape::arrow;
                const ui::cursor_shape cursorShape = uiShell.requested_cursor();
                if (cursorShape != ui::cursor_shape::arrow || lastCursor != ui::cursor_shape::arrow)
                {
                    LPCTSTR idc = IDC_ARROW;
                    switch (cursorShape)
                    {
                    case ui::cursor_shape::arrow:
                        idc = IDC_ARROW;
                        break;
                    case ui::cursor_shape::ibeam:
                        idc = IDC_IBEAM;
                        break;
                    case ui::cursor_shape::hand:
                        idc = IDC_HAND;
                        break;
                    case ui::cursor_shape::resize_ew:
                        idc = IDC_SIZEWE;
                        break;
                    case ui::cursor_shape::resize_ns:
                        idc = IDC_SIZENS;
                        break;
                    case ui::cursor_shape::resize_nesw:
                        idc = IDC_SIZENESW;
                        break;
                    case ui::cursor_shape::resize_nwse:
                        idc = IDC_SIZENWSE;
                        break;
                    case ui::cursor_shape::move:
                        idc = IDC_SIZEALL;
                        break;
                    }
                    SetCursor(LoadCursor(nullptr, idc));
                    lastCursor = cursorShape;
                }
            }
#endif

            m_impl->update_registries();
            m_impl->update_runtime();

            app.present();

            m_impl->m_inputQueue.clear();
        };

        uiShell.set_modal_loop_callback(renderFrame);

        for (; OBLO_PROFILE_FRAME_BEGIN(); OBLO_PROFILE_FRAME_END())
        {
            if constexpr (can_hotreload())
            {
                m_impl->m_moduleManager.poll_hotreload();
            }

            if (!app.process_events())
            {
                break;
            }

            renderFrame();

            bool shouldClose = false;

            switch (m_impl->m_mainWindow->get_last_window_event())
            {
            default:
                break;

            case editor_window_event::minimize:
                mainWindow.minimize();
                break;
            case editor_window_event::maximize:
                mainWindow.maximize();
                break;
            case editor_window_event::restore:
                mainWindow.restore();
                break;

            case editor_window_event::close:
                shouldClose = true;
                break;
            }

            if (shouldClose)
            {
                break;
            }
        }

        mainWindow.set_custom_hit_test({});
        uiShell.set_modal_loop_callback({});
        m_impl->shutdown_ui(uiShell, layoutPath.c_str());
    }

    expected<> app::impl::init(const run_config& cfg)
    {
        const auto bootTime = clock::now();

        debug_assert_hook_install();

        m_runConfig = cfg;
        m_jobManager.init();

        m_logQueue = init_log(bootTime, cfg.appDir);

        log::info("Starting up oblo");
        log::info("Application data is in {}", cfg.appDir);
        log::info("Loading project from {}", cfg.projectPath);

        auto& mm = m_moduleManager;

        m_editorModule = mm.load<editor_app_module>();

        {
            expected project = project_load(cfg.projectPath);

            if (!project)
            {
                return "Failed to load project"_err;
            }

            string_builder projectDir;
            filesystem::parent_path(cfg.projectPath, projectDir);

            m_editorModule->configure_project(projectDir.view(), std::move(*project));
        }

        for (const auto& module : m_editorModule->get_project().modules)
        {
            if (!mm.load(module))
            {
                log::error("Failed to load project module: '{}'", module);
            }
        }

        m_vkEngine = mm.load<vk::vulkan_engine_module>();

        if (!mm.finalize())
        {
            return "Failed to finalize module manager"_err;
        }

        return no_error;
    }

    expected<> app::impl::startup()
    {
        auto& mm = m_moduleManager;

        const auto& project = m_editorModule->get_project();
        const auto& projectDir = m_editorModule->get_project_directory();

        string_builder assetsDir, artifactsDir, sourcesDir;
        assetsDir.append(projectDir).append_path(project.assetsDir);
        artifactsDir.append(projectDir).append_path(project.artifactsDir);
        sourcesDir.append(projectDir).append_path(project.sourcesDir);

        deque<module_repository_descriptor> moduleRepositories;

        for (auto* const provider : mm.find_services<module_repository_provider>())
        {
            provider->fetch(moduleRepositories);
        }

        buffered_array<asset_repository_descriptor, 8> assetRepositories = {
            {
                .name = "assets",
                .assetsDirectory = assetsDir,
                .sourcesDirectory = sourcesDir,
            },
        };

        assetRepositories.reserve(moduleRepositories.size() + 1);

        for (auto& repo : moduleRepositories)
        {
            assetRepositories.emplace_back() = {
                .name = hashed_string_view{repo.name},
                .assetsDirectory = repo.assetsDirectory,
                .sourcesDirectory = repo.sourcesDirectory,
                .flags = repo.flags,
            };
        }

        if (!m_assetRegistry.initialize(assetRepositories, artifactsDir))
        {
            return "Failed to initialize asset registry"_err;
        }

        m_runtimeRegistry = mm.find<runtime_module>()->create_runtime_registry();
        auto& resourceRegistry = m_runtimeRegistry.get_resource_registry();

        register_native_asset_types(m_assetRegistry, mm.find_services<native_asset_provider>());
        register_file_importers(m_assetRegistry, mm.find_services<file_importers_provider>());
        register_resource_types(resourceRegistry, mm.find_services<resource_types_provider>());
        register_artifact_override_appliers(m_assetRegistry, mm.find_services<resource_types_provider>());

        m_assetRegistry.discover_assets(
            asset_discovery_flags::reprocess_dirty | asset_discovery_flags::garbage_collect);

        auto* const resourceProvider = m_assetRegistry.initialize_resource_provider();

        resourceRegistry.register_provider(resourceProvider);

        return no_error;
    }

    void app::impl::shutdown_ui(ui_shell& uiShell, const char* layoutPath)
    {
        uiShell.set_modal_loop_callback({});
        uiShell.save_layout_to_file(layoutPath);
        m_windowManager.shutdown();

        if (!m_editorStatePath.empty())
        {
            if (const auto res = m_editorState.save(m_editorStatePath); !res)
            {
                log::error("Failed to save editor state to '{}'", m_editorStatePath.view());
            }
        }

        uiShell.shutdown(m_vkEngine->get_frame_graph());
    }

    void app::impl::startup_ui(ui_shell& uiShell)
    {
        auto* const options = m_moduleManager.find<oblo::options_module>();
        auto* const reflection = m_moduleManager.find<oblo::reflection::reflection_module>();

        m_windowManager.init();

        auto& globalRegistry = m_windowManager.get_global_service_registry();

        globalRegistry.add<window_manager>().externally_owned(&m_windowManager);
        globalRegistry.add<ui_shell>().externally_owned(&uiShell);

        globalRegistry.add<gpu::gpu_instance>().externally_owned(&m_vkEngine->get_gpu_instance());
        globalRegistry.add<renderer>().externally_owned(&m_vkEngine->get_renderer());
        globalRegistry.add<frame_graph>().externally_owned(&m_vkEngine->get_frame_graph());
        globalRegistry.add<const resource_registry>().externally_owned(&m_runtimeRegistry.get_resource_registry());
        globalRegistry.add<asset_registry>().externally_owned(&m_assetRegistry);
        globalRegistry.add<const property_registry>().externally_owned(&m_runtimeRegistry.get_property_registry());
        globalRegistry.add<const reflection::reflection_registry>().externally_owned(&reflection->get_registry());
        globalRegistry.add<const input_queue>().externally_owned(&m_inputQueue);
        globalRegistry.add<component_factory>().unique();
        globalRegistry.add<const log_queue>().externally_owned(m_logQueue);
        globalRegistry.add<options_manager>().externally_owned(&options->manager());
        globalRegistry.add<registered_commands>().unique();
        globalRegistry.add<shortcut_registry>().unique();
        globalRegistry.add<incremental_id_pool>().unique();
        globalRegistry.add<update_subscriptions>().externally_owned(&m_updateDispatcher);
        auto* const assetEditorManager = globalRegistry.add<asset_editor_manager>().unique(m_assetRegistry,
            m_runtimeRegistry.get_resource_registry());

        m_editorStatePath.clear();
        m_editorStatePath.append(m_editorModule->get_project_directory())
            .append_path(".oblo")
            .append_path("editor_state.json");

        if (const auto res = m_editorState.load(m_editorStatePath); !res)
        {
            log::error("Failed to load editor state from '{}'", m_editorStatePath.view());
        }

        globalRegistry.add<editor_state>().externally_owned(&m_editorState);

        string_builder temporaryDir;
        temporaryDir.append(m_editorModule->get_project_directory()).append_path(".oblo").append_path(".temp");

        auto* editorDirectories = globalRegistry.add<editor_directories>().unique();
        editorDirectories->init(temporaryDir).assert_value();

        const window_handle editorWindow = m_windowManager.create_window<editor_window>(service_registry{});
        m_mainWindow = m_windowManager.try_access<editor_window>(editorWindow);

        // Add all asset editors under the editor window, to make sure they are dockable
        assetEditorManager->set_window_root(editorWindow);

        m_windowManager.create_child_window<asset_browser>(editorWindow);
        m_windowManager.create_child_window<console_window>(editorWindow);

        deque<service_provider_descriptor> serviceRegistrants;

        for (auto* const provider : module_manager::get().find_services<service_provider>())
        {
            serviceRegistrants.clear();
            provider->fetch(serviceRegistrants);

            for (const auto& serviceRegistrant : serviceRegistrants)
            {
                serviceRegistrant.registerServices(globalRegistry);
            }
        }

        bool reopenLastScene = true;
        if (options)
        {
            auto& optMgr = options->manager();
            if (const auto opt = optMgr.find_option(editor_options::ReopenLastScene))
            {
                if (const auto val = optMgr.get_option_value(opt))
                {
                    reopenLastScene = val->get_bool();
                }
            }
        }

        if (reopenLastScene)
        {
            const uuid lastScene = m_editorState.get_last_scene();
            asset_meta meta{};

            if (!lastScene.is_nil() && m_assetRegistry.find_asset_by_id(lastScene, meta) &&
                !meta.nativeAssetType.is_nil())
            {
                if (!assetEditorManager->open_asset(m_windowManager, lastScene, meta.nativeAssetType))
                {
                    log::error("Failed to reopen last scene '{}'", lastScene);
                }
            }
        }
    }

    void app::impl::shutdown()
    {
        // Shutdown all registries first
        m_windowManager.shutdown();
        m_assetRegistry.shutdown();
        m_runtimeRegistry.shutdown();

        m_updateDispatcher.shutdown();

        module_manager::get().shutdown();

        m_jobManager.shutdown();

        debug_assert_hook_remove();
    }

    void app::impl::update_runtime()
    {
        OBLO_PROFILE_SCOPE();
        m_updateDispatcher.dispatch();
    }

    void app::impl::update_registries()
    {
        OBLO_PROFILE_SCOPE();

        m_assetRegistry.update();
        m_runtimeRegistry.get_resource_registry().update();
    }

    void app::impl::update_ui()
    {
        OBLO_PROFILE_SCOPE();

        m_logQueue->flush();

        m_windowManager.update();
        m_editorModule->update();
    }
}