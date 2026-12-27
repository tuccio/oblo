#include <oblo/editor/ui/embedded/fa-solid-900.ttf.h>
#include <oblo/editor/ui/property_table.hpp>
#include <oblo/editor/ui/ui_shell.hpp>

#include <oblo/core/filesystem/file.hpp>
#include <oblo/editor/ui/ui_window_host.hpp>
#include <oblo/input/input_queue.hpp>
#include <oblo/renderer/graph/frame_graph.hpp>
#include <oblo/renderer/graph/frame_graph_registry.hpp>
#include <oblo/ui/renderer/ui_layout_graph.hpp>
#include <oblo/ui/renderer/ui_layout_render_node.hpp>

namespace oblo::editor
{
    struct ui_shell::native_panel_window
    {
        ui::layout_id panelId{};
        string title;
        unique_ptr<ui_native_window> window;
        input_queue inputQueue;
        ui::viewport_id viewport{};
        h32<frame_graph_subgraph> subgraph{};
        dynamic_array<h32<frame_graph_subgraph>> pushSubgraphs;
        vec2u resolution{1, 1};
        bool frameActive{};
        bool closeRequested{};
        bool closable{true};
    };

    namespace
    {
        void init_icon_font(ui::context& ui)
        {
            if (const expected<ui::font_id> iconFont =
                    ui::load_font_from_memory(ui.get_layout(), as_bytes(span{fa_solid_900_ttf})))
            {
                ui.add_fallback_font(ui.get_current_font().font, *iconFont);
            }
        }

        constexpr f32 native_titlebar_height = 26.f;
        constexpr f32 native_window_btn_width = 36.f;

        void begin_native_window_frame(ui::context& ui,
            ui::viewport_id viewport,
            ui_native_window& window,
            string_view title,
            span<const input_event> events,
            time dt,
            vec2u& outResolution,
            bool closable,
            bool& closeRequested)
        {
            const vec2u sz = window.get_size();
            outResolution = {max(sz.x, 1u), max(sz.y, 1u)};
            const f32 winScale = window.get_dpi_scale();
            const f32 logicalW = f32(outResolution.x) / winScale;
            const f32 logicalH = f32(outResolution.y) / winScale;

            ui.begin_viewport_frame(viewport, events, dt, {logicalW, logicalH}, winScale);

            const ui::theme& t = ui.get_theme();
            const ui::container_descriptor winRoot{
                .elementId = ui.make_id("oblo_native_panel_root"),
                .direction = ui::layout_direction::top_to_bottom,
                .width = ui::percent_size(1.f),
                .height = ui::percent_size(1.f),
                .backgroundColor = t.panelBg,
                .borderColor = t.border,
                .borderWidth = 1.f,
                .clipChildren = true,
            };
            ui::begin_container(ui.get_layout(), winRoot);

            // Custom dark titlebar with Minimize / Maximize (Aero Snap) / Close buttons
            constexpr f32 btnW = 36.f;
            const ui::layout_id titleBarId = ui.make_id("oblo_native_titlebar");
            const ui::layout_id minBtnId = ui.make_id("oblo_native_min");
            const ui::layout_id maxBtnId = ui.make_id("oblo_native_max");
            const ui::layout_id closeBtnId = ui.make_id("oblo_native_close");
            const bool isMaximized = window.is_maximized();

            {
                auto bar = ui::container_builder{}
                               .id(titleBarId)
                               .direction(ui::layout_direction::left_to_right)
                               .width(ui::percent_size(1.f))
                               .height(ui::fixed_size(native_titlebar_height))
                               .background_color(t.windowBg)
                               .padding({10.f, btnW * 3.f + 4.f, 0.f, 0.f})
                               .align_y(ui::alignment_y::center)
                               .build(ui.get_layout());

                ui::label(ui, {}, hashed_string_view{title}, {.textColor = t.text});

                const auto windowButton = [&](ui::layout_id id, f32 offsetX, bool danger, auto&& drawGlyph)
                {
                    const bool hov = ui.is_hovered(id);
                    const ui::color hoverBg = danger ? ui::color{0.80f, 0.22f, 0.24f, 0.90f} : t.frameBgHovered;

                    auto b = ui::container_builder{}
                                 .id(id)
                                 .width(ui::fixed_size(btnW))
                                 .height(ui::fixed_size(native_titlebar_height))
                                 .background_color(hov ? hoverBg : ui::color{0.f, 0.f, 0.f, 0.f})
                                 .floating({
                                     .anchorId = titleBarId,
                                     .anchorPoint = ui::alignment::top_right(),
                                     .selfPoint = ui::alignment::top_right(),
                                     .offset = {offsetX, 0.f},
                                 })
                                 .build(ui.get_layout());

                    ui::rect r{};
                    if (ui.get_last_frame_rect(id, r))
                    {
                        drawGlyph(r, hov ? t.text : t.textDisabled);
                    }
                };

                if (closable)
                {
                    windowButton(closeBtnId,
                        0.f,
                        true,
                        [&](const ui::rect& r, ui::color col)
                        {
                            const vec2 c{r.x + r.width * 0.5f, r.y + r.height * 0.5f};
                            ui.draw_line({c.x - 4.5f, c.y - 4.5f}, {c.x + 4.5f, c.y + 4.5f}, col, 1.2f);
                            ui.draw_line({c.x - 4.5f, c.y + 4.5f}, {c.x + 4.5f, c.y - 4.5f}, col, 1.2f);
                        });
                }

                const f32 maxOffset = closable ? -btnW : 0.f;
                const f32 minOffset = closable ? -2.f * btnW : -btnW;

                windowButton(maxBtnId,
                    maxOffset,
                    false,
                    [&](const ui::rect& r, ui::color col)
                    {
                        const vec2 c{r.x + r.width * 0.5f, r.y + r.height * 0.5f};
                        const auto box = [&](f32 ox, f32 oy, f32 size)
                        {
                            const f32 l = c.x + ox, t0 = c.y + oy, rr = l + size, b = t0 + size;
                            ui.draw_line({l, t0}, {rr, t0}, col, 1.1f);
                            ui.draw_line({rr, t0}, {rr, b}, col, 1.1f);
                            ui.draw_line({rr, b}, {l, b}, col, 1.1f);
                            ui.draw_line({l, b}, {l, t0}, col, 1.1f);
                        };

                        if (isMaximized)
                        {
                            box(-4.f, -2.f, 7.f);
                            ui.draw_line({c.x - 2.f, c.y - 4.f}, {c.x + 5.f, c.y - 4.f}, col, 1.1f);
                            ui.draw_line({c.x + 5.f, c.y - 4.f}, {c.x + 5.f, c.y + 3.f}, col, 1.1f);
                        }
                        else
                        {
                            box(-4.5f, -4.5f, 9.f);
                        }
                    });

                windowButton(minBtnId,
                    minOffset,
                    false,
                    [&](const ui::rect& r, ui::color col)
                    {
                        const vec2 c{r.x + r.width * 0.5f, r.y + r.height * 0.5f};
                        ui.draw_line({c.x - 4.5f, c.y + 0.5f}, {c.x + 4.5f, c.y + 0.5f}, col, 1.1f);
                    });
            }

            if (closable && ui.was_clicked(closeBtnId))
            {
                closeRequested = true;
            }
            else if (ui.was_clicked(maxBtnId))
            {
                if (isMaximized)
                {
                    window.restore();
                }
                else
                {
                    window.maximize();
                }
            }
            else if (ui.was_clicked(minBtnId))
            {
                window.minimize();
            }

            // Content container below the titlebar
            const ui::container_descriptor contentDesc{
                .elementId = ui.make_id("oblo_native_panel_content"),
                .direction = ui::layout_direction::top_to_bottom,
                .width = ui::percent_size(1.f),
                .height = ui::fill_size(),
                .backgroundColor = t.panelBg,
                .clipChildren = true,
            };
            ui::begin_container(ui.get_layout(), contentDesc);
        }
    }

    ui_shell::ui_shell() = default;
    ui_shell::~ui_shell() = default;

    bool ui_shell::init(frame_graph& fg, ui_window_host* windowHost)
    {
        if (m_initialized)
        {
            return true;
        }

        m_windowHost = windowHost;
        m_dockSpace.set_external_floating_windows(m_windowHost != nullptr);

        if (!m_ui.init())
        {
            return false;
        }

        init_icon_font(m_ui);

        frame_graph_registry registry;
        registry.register_node<ui_layout_render_node>();
        registry.register_node<ui_external_image_push_node>();

        m_graphTemplate = ui_layout_view::create(registry);
        m_pushImageTemplate = ui_external_image_push_view::create(registry);
        m_subgraph = fg.instantiate(m_graphTemplate, "Main window");
        m_activeUi = &m_ui;
        m_activeSubgraph = m_subgraph;
        m_activePushSubgraphs = &m_pushSubgraphs;
        m_initialized = true;
        return true;
    }

    void ui_shell::shutdown(frame_graph& fg)
    {
        if (!m_initialized)
        {
            return;
        }

        for (auto& winPtr : m_nativeWindows)
        {
            if (winPtr)
            {
                destroy_native_window(fg, *winPtr);
            }
        }
        m_nativeWindows.clear();

        for (const auto h : m_pushSubgraphs)
        {
            fg.remove(h);
        }
        m_pushSubgraphs.clear();

        if (m_subgraph)
        {
            fg.remove(m_subgraph);
            m_subgraph = {};
        }

        m_atlasCache.clear();
        m_gameUiAtlasCache.clear();
        m_ui.shutdown();
        m_activeUi = &m_ui;
        m_activeSubgraph = {};
        m_activePushSubgraphs = &m_pushSubgraphs;
        m_windowHost = nullptr;
        m_initialized = false;
    }

    void ui_shell::set_modal_loop_callback(function_ref<void()> fn)
    {
        m_modalLoopCallback = fn;
        if (m_windowHost)
        {
            if (auto* const mainWin = m_windowHost->get_main_window())
            {
                mainWin->set_modal_loop_callback(fn);
            }
        }
        for (auto& winPtr : m_nativeWindows)
        {
            if (winPtr && winPtr->window)
            {
                winPtr->window->set_modal_loop_callback(fn);
            }
        }
    }

    ui_shell::native_panel_window* ui_shell::find_native_window(ui::layout_id id)
    {
        for (auto& winPtr : m_nativeWindows)
        {
            if (winPtr && winPtr->panelId == id)
            {
                return winPtr.get();
            }
        }
        return nullptr;
    }

    void ui_shell::set_clipboard_callbacks(ui::clipboard_callbacks cb)
    {
        m_clipboardCallbacks = cb;
        m_ui.set_clipboard_callbacks(cb);
    }

    ui::cursor_shape ui_shell::requested_cursor() const
    {
        if (const auto c = m_ui.requested_cursor({}); c != ui::cursor_shape::arrow)
        {
            return c;
        }
        for (const auto& winPtr : m_nativeWindows)
        {
            if (winPtr)
            {
                if (const auto c = m_ui.requested_cursor(winPtr->viewport); c != ui::cursor_shape::arrow)
                {
                    return c;
                }
            }
        }
        return ui::cursor_shape::arrow;
    }

    ui_shell::native_panel_window* ui_shell::create_native_window(
        frame_graph& fg, ui::layout_id id, string_view title, ui::rect bounds, bool closable)
    {
        if (!m_windowHost)
        {
            return nullptr;
        }

        auto win = allocate_unique<native_panel_window>();
        win->panelId = id;
        win->title = title;
        win->closable = closable;

        ui_native_window* const mainWin = m_windowHost->get_main_window();
        const f32 scale = mainWin ? mainWin->get_dpi_scale() : 1.f;
        const u32 physW = u32(max(bounds.width * scale, 240.f));
        const u32 physH = u32(max(bounds.height * scale, 180.f));
        const vec2i screenPos = mainWin ? mainWin->client_to_screen({i32(bounds.x * scale), i32(bounds.y * scale)})
                                        : vec2i{i32(bounds.x), i32(bounds.y)};

        win->window = m_windowHost->create_window(win->title.c_str(),
            screenPos,
            {physW, physH},
            native_titlebar_height,
            native_window_btn_width * (closable ? 3.f : 2.f));

        if (!win->window)
        {
            return nullptr;
        }

        win->window->set_input_queue(&win->inputQueue);

        win->viewport = m_ui.create_viewport();
        if (!win->viewport)
        {
            win->window->destroy();
            return nullptr;
        }

        win->subgraph = fg.instantiate(m_graphTemplate, "Native window");
        win->window->set_output(win->subgraph, ui_layout_view::OutLayoutImage);

        const vec2u sz = win->window->get_size();
        win->resolution = {max(sz.x, 1u), max(sz.y, 1u)};

        native_panel_window* const winRaw = m_nativeWindows.emplace_back(std::move(win)).get();
        if (m_modalLoopCallback)
        {
            winRaw->window->set_modal_loop_callback(m_modalLoopCallback);
        }

        return winRaw;
    }

    void ui_shell::destroy_native_window(frame_graph& fg, native_panel_window& win)
    {
        for (const auto h : win.pushSubgraphs)
        {
            fg.remove(h);
        }
        win.pushSubgraphs.clear();

        if (win.subgraph)
        {
            fg.remove(win.subgraph);
            win.subgraph = {};
        }

        m_ui.destroy_viewport(win.viewport);
        win.viewport = {};
        if (win.window)
        {
            win.window->set_input_queue(nullptr);
            win.window->destroy();
        }
    }

    bool ui_shell::load_layout_from_file(cstring_view path)
    {
        dynamic_array<char> content;
        const auto loaded = filesystem::load_text_file_into_memory(content, path);
        if (!loaded || loaded->empty() || loaded->size() > 1024 * 1024)
        {
            return false;
        }
        return m_dockSpace.load_layout(string_view{loaded->data(), loaded->size()});
    }

    bool ui_shell::save_layout_to_file(cstring_view path) const
    {
        string_builder out;
        m_dockSpace.save_layout(out);
        const auto bytes = as_bytes(span<const char>{out.data(), out.size()});
        return bool(filesystem::write_file(path, bytes, filesystem::write_mode::binary));
    }

    void ui_shell::begin_frame(frame_graph& fg, span<const input_event> events, time dt, vec2u resolution, f32 dpiScale)
    {
        m_currentFrameGraph = &fg;
        m_currentDt = dt;
        m_activeUi = &m_ui;
        m_activeSubgraph = m_subgraph;
        m_activePushSubgraphs = &m_pushSubgraphs;

        for (const auto h : m_pushSubgraphs)
        {
            fg.remove(h);
        }
        m_pushSubgraphs.clear();

        m_atlasCache.begin_frame();
        m_gameUiAtlasCache.begin_frame();
        m_resolution = {max(resolution.x, 1u), max(resolution.y, 1u)};
        m_dtSeconds = to_f32_seconds(dt);
        m_dockAreaActive = false;
        m_mainInputEvents = events;
        m_activeInputEvents = events;

        m_ui.begin_frame(events, dt, {f32(m_resolution.x) / dpiScale, f32(m_resolution.y) / dpiScale}, dpiScale);

        const ui::container_descriptor rootDesc{
            .elementId = m_ui.make_id("oblo_shell_root"),
            .direction = ui::layout_direction::top_to_bottom,
            .width = ui::percent_size(1.f),
            .height = ui::percent_size(1.f),
            .backgroundColor = m_ui.get_theme().windowBg,
        };
        ui::begin_container(m_ui.get_layout(), rootDesc);

        for (auto it = m_nativeWindows.begin(); it != m_nativeWindows.end();)
        {
            auto& win = **it;
            for (const auto h : win.pushSubgraphs)
            {
                fg.remove(h);
            }
            win.pushSubgraphs.clear();
            win.frameActive = false;

            if (!win.window || !win.window->is_open())
            {
                const ui::layout_id closedId = win.panelId;
                destroy_native_window(fg, win);
                it = m_nativeWindows.erase(it);
                m_dockSpace.close_panel(closedId);
                continue;
            }

            if (!m_dockSpace.is_floating(win.panelId))
            {
                destroy_native_window(fg, win);
                it = m_nativeWindows.erase(it);
                continue;
            }

            if (win.window->is_ready() && !win.window->is_minimized())
            {
                // Keep m_dockSpace's floating bounds in sync with the native OS window so save_layout()
                // persists the user's moved/resized geometry.
                if (m_windowHost && !win.window->is_maximized())
                {
                    ui_native_window* const mainWin = m_windowHost->get_main_window();
                    const f32 scale = mainWin ? mainWin->get_dpi_scale() : 1.f;
                    if (scale > 0.f)
                    {
                        const vec2i screenPos = win.window->client_to_screen({0, 0});
                        const vec2i clientPos = mainWin ? mainWin->screen_to_client(screenPos) : screenPos;
                        const vec2u physSize = win.window->get_size();
                        m_dockSpace.set_floating_bounds(win.panelId,
                            {
                                f32(clientPos.x) / scale,
                                f32(clientPos.y) / scale,
                                f32(physSize.x) / scale,
                                f32(physSize.y) / scale,
                            });
                    }
                }

                begin_native_window_frame(m_ui,
                    win.viewport,
                    *win.window,
                    win.title,
                    win.inputQueue.get_events(),
                    dt,
                    win.resolution,
                    win.closable,
                    win.closeRequested);
                win.frameActive = true;
            }

            ++it;
        }

        m_ui.set_active_viewport({});
    }

    void ui_shell::begin_dock_area(f32 topOffset)
    {
        const f32 scale = m_ui.dpi_scale();
        const f32 logicalW = f32(m_resolution.x) / scale;
        const f32 logicalH = f32(m_resolution.y) / scale;
        const f32 h = max(logicalH - topOffset, 1.f);
        m_dockSpace.begin_dock_space(m_ui, {0.f, topOffset, logicalW, h});
        m_dockAreaActive = true;
    }

    bool ui_shell::begin_panel(
        hashed_string_view panelId, string_view title, bool* pOpen, ui::dock_zone defaultZone, vec2 defaultSize)
    {
        const ui::layout_id id = make_panel_id(panelId);

        if (!m_dockSpace.find_panel_leaf(id) && !m_dockSpace.is_floating(id))
        {
            if (m_panelTitles.contains(id))
            {
                // Panel was previously registered and closed by the user.
                m_panelTitles.erase(id);
                if (pOpen)
                {
                    *pOpen = false;
                }
                return false;
            }

            auto [it, _] = m_panelTitles.emplace(id, allocate_unique<string>(title));
            if (defaultZone == ui::dock_zone::none)
            {
                ui::rect initialBounds{};
                if (!m_dockSpace.try_get_last_floating_bounds(id, initialBounds))
                {
                    const f32 scale = m_ui.dpi_scale();
                    const f32 logicalW = f32(m_resolution.x) / scale;
                    const f32 logicalH = f32(m_resolution.y) / scale;
                    const f32 w = min(defaultSize.x, max(320.f, logicalW - 64.f));
                    const f32 h = min(defaultSize.y, max(240.f, logicalH - 80.f));
                    initialBounds = {(logicalW - w) * 0.5f, max(32.f, (logicalH - h) * 0.5f), w, h};
                }
                m_dockSpace.set_panel_info(id, hashed_string_view{string_view{*it->second}}, pOpen != nullptr);
                m_dockSpace.undock_panel(id, initialBounds);
            }
            else
            {
                const h32<ui::dock_node> rootLeaf = m_dockSpace.root();
                m_dockSpace.add_panel(id,
                    hashed_string_view{string_view{*it->second}},
                    rootLeaf,
                    defaultZone,
                    pOpen != nullptr);
            }
        }
        else if (!m_panelTitles.contains(id))
        {
            // Panel was restored from a saved layout file; bind its title now.
            auto [it, _] = m_panelTitles.emplace(id, allocate_unique<string>(title));
            m_dockSpace.set_panel_info(id, hashed_string_view{string_view{*it->second}}, pOpen != nullptr);
        }

        if (m_windowHost && m_dockSpace.is_floating(id))
        {
            native_panel_window* win = find_native_window(id);
            if (!win && m_currentFrameGraph)
            {
                ui::rect initialBounds{100.f, 100.f, defaultSize.x, defaultSize.y};
                for (const auto& fp : m_dockSpace.get_floating_panels())
                {
                    if (fp.panelId == id)
                    {
                        initialBounds = fp.bounds;
                        break;
                    }
                }
                win = create_native_window(*m_currentFrameGraph, id, title, initialBounds, pOpen != nullptr);
            }

            if (win && win->window && win->window->is_ready() && !win->window->is_minimized())
            {
                win->closable = (pOpen != nullptr);
                if (!win->frameActive)
                {
                    begin_native_window_frame(m_ui,
                        win->viewport,
                        *win->window,
                        win->title,
                        {},
                        m_currentDt,
                        win->resolution,
                        win->closable,
                        win->closeRequested);
                    win->frameActive = true;
                }

                m_ui.set_active_viewport(win->viewport);
                const f32 winScale = m_ui.dpi_scale();
                m_currentPanelRect = {
                    0.f,
                    native_titlebar_height,
                    f32(win->resolution.x) / winScale,
                    max(f32(win->resolution.y) / winScale - native_titlebar_height, 1.f),
                };
                m_activeInputEvents = win->inputQueue.get_events();
                m_activeSubgraph = win->subgraph;
                m_activePushSubgraphs = &win->pushSubgraphs;
                m_ui.push_id(id.value);
                return true;
            }

            return false;
        }

        for (const auto& vis : m_dockSpace.get_visible_panels())
        {
            if (vis.panelId == id)
            {
                m_currentPanelRect = vis.contentRect;
                ui::layout_id panelElementId{};

                {
                    const ui::id_scope panelBodyScope{m_ui, "panel_body"};
                    panelElementId = m_ui.make_id(id.value);
                }

                const ui::container_descriptor desc{
                    .elementId = panelElementId,
                    .direction = ui::layout_direction::top_to_bottom,
                    .width = ui::fixed_size(max(vis.contentRect.width, 1.f)),
                    .height = ui::fixed_size(max(vis.contentRect.height, 1.f)),
                    .backgroundColor = m_ui.get_theme().panelBg,
                    .floating =
                        {
                            .anchorPoint = ui::alignment::top_left(),
                            .selfPoint = ui::alignment::top_left(),
                            .offset = {vis.contentRect.x, vis.contentRect.y},
                            .layer = vis.zOrder.layer,
                            .layerGroup = vis.zOrder.group,
                            .localOffset = vis.zOrder.local,
                            .ignoreParentClip = true,
                            .anchorToViewport = true,
                        },
                    .isFloating = true,
                    .clipChildren = true,
                };
                ui::begin_container(m_ui.get_layout(), desc);
                m_ui.push_id(id.value);
                return true;
            }
        }

        return false;
    }

    void ui_shell::end_panel()
    {
        if (m_ui.active_viewport())
        {
            m_ui.pop_id();
            m_ui.set_active_viewport({});
            m_activeInputEvents = m_mainInputEvents;
            m_activeSubgraph = m_subgraph;
            m_activePushSubgraphs = &m_pushSubgraphs;
            return;
        }

        m_ui.pop_id();
        ui::end_container(m_ui.get_layout());
    }

    void ui_shell::remove_panel(hashed_string_view panelId)
    {
        const ui::layout_id id{u32(panelId.hash())};
        m_dockSpace.close_panel(id);
        m_panelTitles.erase(id);
    }

    bool ui_shell::focus_panel(hashed_string_view panelId)
    {
        const ui::layout_id id{u32(panelId.hash())};
        if (auto* const nativeWin = find_native_window(id))
        {
            if (nativeWin->window)
            {
                if (nativeWin->window->is_minimized())
                {
                    nativeWin->window->restore();
                }
                nativeWin->window->bring_to_front();
                return true;
            }
        }
        return m_dockSpace.focus_panel(id);
    }

    h32<ui::texture> ui_shell::add_external_image(
        frame_graph& fg, h32<frame_graph_subgraph> subgraph, string_view output)
    {
        auto& pushList = *m_activePushSubgraphs;
        const u32 slot = pushList.size32();
        const auto pushGraph = fg.instantiate(m_pushImageTemplate, "Push image");

        fg.connect(subgraph, output, pushGraph, ui_external_image_push_view::InTexture);
        fg.set_input(pushGraph, ui_external_image_push_view::InSlot, slot).assert_value();
        fg.connect(pushGraph,
            ui_external_image_push_view::OutImageSink,
            m_activeSubgraph,
            ui_layout_view::InExternalImages);

        pushList.push_back(pushGraph);
        return make_external_texture_id(slot);
    }

    void ui_shell::end_frame(frame_graph& fg)
    {
        if (m_windowHost)
        {
            ui_native_window* const mainWin = m_windowHost->get_main_window();
            const vec2i cursorScreen = m_windowHost->get_cursor_screen_position();
            const vec2i mainClient = mainWin ? mainWin->screen_to_client(cursorScreen) : cursorScreen;
            const f32 mainScale = m_ui.dpi_scale();
            const vec2 mainLogical{f32(mainClient.x) / mainScale, f32(mainClient.y) / mainScale};

            for (auto& winPtr : m_nativeWindows)
            {
                if (!winPtr || !winPtr->window)
                {
                    continue;
                }
                auto& win = *winPtr;
                if (win.closeRequested)
                {
                    win.closeRequested = false;
                    if (win.closable)
                    {
                        m_dockSpace.close_panel(win.panelId);
                        continue;
                    }
                }

                if (win.window->is_moving())
                {
                    m_dockSpace.preview_and_dock_external(m_ui, win.panelId, mainLogical, false);
                }
                else if (win.window->consume_finished_moving())
                {
                    m_dockSpace.preview_and_dock_external(m_ui, win.panelId, mainLogical, true);
                }
            }
        }

        for (auto& winPtr : m_nativeWindows)
        {
            if (!winPtr)
            {
                continue;
            }
            auto& win = *winPtr;
            if (win.frameActive)
            {
                m_ui.set_active_viewport(win.viewport);
                ui::end_container(m_ui.get_layout());
                ui::end_container(m_ui.get_layout());
                m_ui.end_viewport_frame(win.viewport);
            }
        }

        m_ui.set_active_viewport({});

        if (m_dockAreaActive)
        {
            m_dockSpace.end_dock_space(m_ui);
            m_dockAreaActive = false;
        }

        ui::end_container(m_ui.get_layout());
        m_ui.end_frame();

        const span<const ui::texture> textures = m_ui.get_textures();
        const span<const ui::texture_command> textureCommands = m_ui.get_texture_commands();

        for (auto& winPtr : m_nativeWindows)
        {
            if (!winPtr)
            {
                continue;
            }
            auto& win = *winPtr;
            const span<const ui::draw_command> cmds =
                win.frameActive ? m_ui.get_draw_commands(win.viewport) : span<const ui::draw_command>{};
            fg.set_input(win.subgraph, ui_layout_view::InResolution, win.resolution).assert_value();
            fg.set_input(win.subgraph, ui_layout_view::InDrawCommands, cmds).assert_value();
            fg.set_input(win.subgraph, ui_layout_view::InTextures, textures).assert_value();
            fg.set_input(win.subgraph, ui_layout_view::InTextureCommands, textureCommands).assert_value();
            fg.set_input(win.subgraph, ui_layout_view::InAtlasCache, &m_atlasCache).assert_value();
            win.frameActive = false;
            win.inputQueue.clear();
        }

        fg.set_input(m_subgraph, ui_layout_view::InResolution, m_resolution).assert_value();
        fg.set_input(m_subgraph, ui_layout_view::InDrawCommands, m_ui.get_draw_commands()).assert_value();
        fg.set_input(m_subgraph, ui_layout_view::InTextures, textures).assert_value();
        fg.set_input(m_subgraph, ui_layout_view::InTextureCommands, textureCommands).assert_value();
        fg.set_input(m_subgraph, ui_layout_view::InAtlasCache, &m_atlasCache).assert_value();
    }

    h32<ui::texture> ui_shell::render_game_ui(frame_graph& fg, const ui::context& gameUi, vec2u resolution)
    {
        const span<const ui::draw_command> drawCommands = gameUi.get_draw_commands();
        if (drawCommands.empty())
        {
            return {};
        }

        if (!m_gameUiSubgraph)
        {
            m_gameUiSubgraph = fg.instantiate(m_graphTemplate, "Game UI Overlay");
        }

        const vec2u clampedRes{max(resolution.x, 1u), max(resolution.y, 1u)};
        fg.set_input(m_gameUiSubgraph, ui_layout_view::InResolution, clampedRes).assert_value();
        fg.set_input(m_gameUiSubgraph, ui_layout_view::InDrawCommands, drawCommands).assert_value();
        fg.set_input(m_gameUiSubgraph, ui_layout_view::InTextures, gameUi.get_textures()).assert_value();
        fg.set_input(m_gameUiSubgraph, ui_layout_view::InTextureCommands, gameUi.get_texture_commands()).assert_value();
        fg.set_input(m_gameUiSubgraph, ui_layout_view::InAtlasCache, &m_gameUiAtlasCache).assert_value();

        return add_external_image(fg, m_gameUiSubgraph, ui_layout_view::OutLayoutImage);
    }
}
