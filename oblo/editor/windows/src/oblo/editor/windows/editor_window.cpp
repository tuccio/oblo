#include <oblo/editor/windows/editor_window.hpp>

#include <oblo/core/debug.hpp>
#include <oblo/core/formatters/uuid_formatter.hpp>
#include <oblo/editor/service_context.hpp>
#include <oblo/editor/services/asset_editor_manager.hpp>
#include <oblo/editor/services/shortcut_registry.hpp>
#include <oblo/editor/services/undo_stack.hpp>
#include <oblo/editor/ui/editor_theme.hpp>
#include <oblo/editor/ui/ui_shell.hpp>
#include <oblo/editor/window_manager.hpp>
#include <oblo/editor/window_update_context.hpp>
#include <oblo/editor/windows/command_palette_window.hpp>
#include <oblo/editor/windows/frame_capture_window.hpp>
#include <oblo/editor/windows/frame_graph_window.hpp>
#include <oblo/editor/windows/history_window.hpp>
#include <oblo/editor/windows/inspector.hpp>
#include <oblo/editor/windows/options_editor.hpp>
#include <oblo/editor/windows/scene_hierarchy.hpp>
#include <oblo/editor/windows/shortcuts_window.hpp>
#include <oblo/editor/windows/viewport.hpp>
#include <oblo/log/log.hpp>
#include <oblo/renderer/events/gi_reset_event.hpp>
#include <oblo/renderer/graph/frame_graph.hpp>
#include <oblo/renderer/renderer.hpp>
#include <oblo/resource/resource_ptr.hpp>
#include <oblo/resource/resource_ref.hpp>
#include <oblo/resource/resource_registry.hpp>
#include <oblo/scene/resources/texture.hpp>
#include <oblo/ui/ui.hpp>

#include <sstream>

namespace oblo::editor
{
    namespace
    {
        uuid find_scene_asset(asset_editor_manager* assetEditorManager)
        {
            uuid sceneAssetId{};

            if (assetEditorManager)
            {
                constexpr uuid sceneAssetType = "9d257a82-a911-43c8-b8fb-1babd7117620"_uuid;
                sceneAssetId = assetEditorManager->find_unique_asset_editor(sceneAssetType);
            }

            return sceneAssetId;
        }
    }

    void editor_window::init(const window_update_context& ctx)
    {
        m_assetEditorManager = ctx.services.find<asset_editor_manager>();
    }

    bool editor_window::update(const window_update_context& ctx)
    {
        m_lastEvent = editor_window_event::none;

        auto* const shell = ctx.services.find<ui_shell>();
        if (!shell)
        {
            return true;
        }

        if (!m_appIconTex)
        {
            if (auto* const resources = ctx.services.find<const resource_registry>())
            {
                constexpr resource_ref<texture> logo16{"a4bd2040-ab3e-13d5-a632-a5165705279d"_uuid};
                if (auto tex = resources->get_resource(logo16))
                {
                    tex.load_sync();
                    if (tex.is_successfully_loaded())
                    {
                        const auto desc = tex->get_description();
                        const auto data = tex->get_data(0, 0, 0);
                        m_appIconTex = shell->ui().create_rgba_texture(desc.width, desc.height, data);
                    }
                }
            }
        }

        ui::context& uiCtx = shell->ui();
        const ui::theme& t = uiCtx.get_theme();
        const auto* const shortcutReg = ctx.services.find<shortcut_registry>();

        if (shortcutReg && shortcutReg->is_triggered(uiCtx, shortcuts::command_palette))
        {
            ctx.windowManager.create_child_window<command_palette_window>(ctx.windowHandle,
                window_flags::unique_sibling,
                {});
        }

        constexpr f32 barHeight = 28.f;
        constexpr f32 toolbarHeight = 28.f;

        const ui::layout_id barId = uiCtx.make_id("main_bar");
        const ui::layout_id endId = uiCtx.make_id("main_bar_menus_end");
        const ui::layout_id minId = uiCtx.make_id("wnd_min");
        const ui::layout_id maxId = uiCtx.make_id("wnd_max");
        const ui::layout_id closeId = uiCtx.make_id("wnd_close");

        {
            auto root = ui::container_builder{}
                            .id(barId)
                            .direction(ui::layout_direction::left_to_right)
                            .width(ui::percent_size(1.f))
                            .height(ui::fixed_size(barHeight))
                            .background_color(t.panelBg)
                            .padding({10.f, 0.f, 0.f, 0.f})
                            .gap(2.f)
                            .align_y(ui::alignment_y::center)
                            .build(uiCtx.get_layout());

            // App icon
            const ui::layout_id iconId = uiCtx.make_id("app_icon");
            {
                auto iconBox = ui::container_builder{}
                                   .id(iconId)
                                   .width(ui::fixed_size(16.f))
                                   .height(ui::fixed_size(16.f))
                                   .background_color(m_appIconTex ? ui::color{0.f, 0.f, 0.f, 0.f} : t.accent)
                                   .corner_radius(m_appIconTex ? 0.f : 3.f)
                                   .build(uiCtx.get_layout());
            }

            if (m_appIconTex)
            {
                ui::rect iconRect{};
                if (uiCtx.get_last_frame_rect(iconId, iconRect))
                {
                    ui::draw_command iconCmd{};
                    iconCmd.kind = ui::draw_command_kind::textured_rect;
                    iconCmd.fill = {1.f, 1.f, 1.f, 1.f};
                    iconCmd.texturedRect = {
                        .bounds = iconRect,
                        .uvRect = {0.f, 0.f, 1.f, 1.f},
                        .texture = m_appIconTex,
                    };
                    uiCtx.add_draw_command(iconCmd);
                }
            }

            {
                auto sp = ui::container_builder{}
                              .width(ui::fixed_size(6.f))
                              .height(ui::fixed_size(1.f))
                              .build(uiCtx.get_layout());
            }

            const ui::layout_id fileId = uiCtx.make_id("menu_file");
            const ui::layout_id editId = uiCtx.make_id("menu_edit");
            const ui::layout_id windowsId = uiCtx.make_id("menu_windows");
            const ui::layout_id devId = uiCtx.make_id("menu_dev");

            if (ui::begin_menu(uiCtx, fileId, "File"_hsv))
            {
                const uuid sceneAssetId = find_scene_asset(m_assetEditorManager);

                if (ui::menu_item(uiCtx, uiCtx.make_id("save_scene"), "Save Scene"_hsv) && !sceneAssetId.is_nil())
                {
                    if (!m_assetEditorManager->save_asset(ctx.windowManager, sceneAssetId))
                    {
                        log::error("Failed to save scene {}", sceneAssetId);
                    }

                    ui::close_popup(uiCtx, fileId);
                }

                ui::end_menu(uiCtx);
            }

            if (ui::begin_menu(uiCtx, editId, "Edit"_hsv))
            {
                undo_stack* sceneUndo{};
                const uuid sceneAssetId = find_scene_asset(m_assetEditorManager);
                if (!sceneAssetId.is_nil())
                {
                    if (const auto h = m_assetEditorManager->get_asset_window(sceneAssetId))
                    {
                        if (auto* const localServices = ctx.windowManager.get_window_services(h))
                        {
                            sceneUndo = localServices->find<undo_stack>();
                        }
                    }
                }

                const bool canUndo = sceneUndo && sceneUndo->can_undo();
                const bool canRedo = sceneUndo && sceneUndo->can_redo();

                const hashed_string_view undoShortcut =
                    shortcutReg ? hashed_string_view{shortcutReg->get_display(shortcuts::undo)} : "Ctrl+Z"_hsv;
                const hashed_string_view redoShortcut =
                    shortcutReg ? hashed_string_view{shortcutReg->get_display(shortcuts::redo)} : "Ctrl+Y"_hsv;

                if (!canUndo)
                {
                    uiCtx.begin_disabled();
                }
                if (ui::menu_item(uiCtx, uiCtx.make_id("e_undo"), "Undo"_hsv, undoShortcut) && canUndo)
                {
                    sceneUndo->undo();
                    ui::close_popup(uiCtx, editId);
                }
                if (!canUndo)
                {
                    uiCtx.end_disabled();
                }

                if (!canRedo)
                {
                    uiCtx.begin_disabled();
                }
                if (ui::menu_item(uiCtx, uiCtx.make_id("e_redo"), "Redo"_hsv, redoShortcut) && canRedo)
                {
                    sceneUndo->redo();
                    ui::close_popup(uiCtx, editId);
                }
                if (!canRedo)
                {
                    uiCtx.end_disabled();
                }

                ui::end_menu(uiCtx);
            }

            if (ui::begin_menu(uiCtx, windowsId, "Windows"_hsv))
            {
                const uuid sceneAssetId = find_scene_asset(m_assetEditorManager);
                const window_handle sceneWindow =
                    !sceneAssetId.is_nil() ? m_assetEditorManager->get_asset_window(sceneAssetId) : window_handle{};
                const bool hasScene = bool{sceneWindow};

                if (!hasScene)
                {
                    uiCtx.begin_disabled();
                }

                if (ui::menu_item(uiCtx, uiCtx.make_id("w_viewport"), "Viewport"_hsv) && hasScene)
                {
                    ctx.windowManager.create_child_window<viewport>(sceneWindow);
                    ui::close_popup(uiCtx, windowsId);
                }

                if (ui::menu_item(uiCtx, uiCtx.make_id("w_hierarchy"), "Hierarchy"_hsv) && hasScene)
                {
                    if (!ctx.windowManager.create_child_window<scene_hierarchy>(sceneWindow,
                            window_flags::unique_sibling,
                            {}))
                    {
                        shell->focus_panel("hierarchy"_hsv);
                    }
                    ui::close_popup(uiCtx, windowsId);
                }

                if (ui::menu_item(uiCtx, uiCtx.make_id("w_inspector"), "Inspector"_hsv) && hasScene)
                {
                    if (!ctx.windowManager.create_child_window<inspector>(sceneWindow, window_flags::unique_sibling, {}))
                    {
                        shell->focus_panel("inspector"_hsv);
                    }
                    ui::close_popup(uiCtx, windowsId);
                }

                if (ui::menu_item(uiCtx, uiCtx.make_id("w_history"), "History"_hsv) && hasScene)
                {
                    if (!ctx.windowManager.create_child_window<history_window>(sceneWindow,
                            window_flags::unique_sibling,
                            {}))
                    {
                        shell->focus_panel("history"_hsv);
                    }
                    ui::close_popup(uiCtx, windowsId);
                }

                if (!hasScene)
                {
                    uiCtx.end_disabled();
                }

                if (ui::menu_item(uiCtx, uiCtx.make_id("w_options"), "Options"_hsv))
                {
                    if (!ctx.windowManager.create_child_window<options_editor>(ctx.windowHandle,
                            window_flags::unique_sibling,
                            {}))
                    {
                        shell->focus_panel("options"_hsv);
                    }
                    ui::close_popup(uiCtx, windowsId);
                }

                if (ui::menu_item(uiCtx, uiCtx.make_id("w_shortcuts"), "Shortcuts"_hsv))
                {
                    if (!ctx.windowManager.create_child_window<shortcuts_window>(ctx.windowHandle,
                            window_flags::unique_sibling,
                            {}))
                    {
                        shell->focus_panel("shortcuts"_hsv);
                    }
                    ui::close_popup(uiCtx, windowsId);
                }

                ui::end_menu(uiCtx);
            }

            if (ui::begin_menu(uiCtx, devId, "Dev"_hsv))
            {
                if (ui::menu_item(uiCtx, uiCtx.make_id("d_fg"), "Frame Graph"_hsv))
                {
                    ctx.windowManager.create_child_window<frame_graph_window>(ctx.windowHandle,
                        window_flags::unique_sibling,
                        {});
                    ui::close_popup(uiCtx, devId);
                }

                if (ui::menu_item(uiCtx, uiCtx.make_id("d_profiler"), "Frame Capture"_hsv))
                {
                    ctx.windowManager.create_child_window<frame_capture_window>(ctx.windowHandle,
                        window_flags::unique_sibling,
                        {});
                    ui::close_popup(uiCtx, devId);
                }

                if (auto* const renderer = ctx.services.find<oblo::renderer>())
                {
                    const bool profiling = renderer->is_profiling_enabled();

                    if (ui::menu_item(uiCtx, uiCtx.make_id("d_gpu_prof"), "GPU Profiling"_hsv, {}, profiling))
                    {
                        renderer->set_profiling_enabled(!profiling);
                        ui::close_popup(uiCtx, devId);
                    }

                    if (ui::menu_item(uiCtx, uiCtx.make_id("d_gi"), "Reset GI"_hsv))
                    {
                        renderer->get_frame_graph().push_event(gi_reset_event{});
                        ui::close_popup(uiCtx, devId);
                    }

                    if (ui::menu_item(uiCtx, uiCtx.make_id("d_copy_fg"), "Copy frame graph to clipboard"_hsv))
                    {
                        std::stringstream ss;
                        renderer->get_frame_graph().write_dot(ss);
                        uiCtx.set_clipboard_text(ss.str());
                        ui::close_popup(uiCtx, devId);
                    }
                }

                ui::end_menu(uiCtx);
            }

            {
                auto marker = ui::container_builder{}
                                  .id(endId)
                                  .width(ui::fixed_size(1.f))
                                  .height(ui::fixed_size(1.f))
                                  .build(uiCtx.get_layout());
            }

            constexpr f32 btnW = 40.f;

            const auto glyphColor = [&](ui::layout_id id)
            { return uiCtx.is_hovered(id) ? ui::color{1.f, 1.f, 1.f, 1.f} : t.text; };

            const auto windowButton = [&](ui::layout_id id, f32 offsetX, bool danger, auto&& drawGlyph)
            {
                const bool hov = uiCtx.is_hovered(id);
                const ui::color hoverBg = danger ? g_editorTheme.danger : t.frameBgHovered;

                auto b = ui::container_builder{}
                             .id(id)
                             .width(ui::fixed_size(btnW))
                             .height(ui::fixed_size(barHeight))
                             .background_color(hov ? hoverBg : ui::color{0.f, 0.f, 0.f, 0.f})
                             .floating({
                                 .anchorId = barId,
                                 .anchorPoint = ui::alignment::top_right(),
                                 .selfPoint = ui::alignment::top_right(),
                                 .offset = {offsetX, 0.f},
                             })
                             .build(uiCtx.get_layout());

                ui::rect r{};
                if (uiCtx.get_last_frame_rect(id, r))
                {
                    drawGlyph(r, glyphColor(id));
                }
            };

            windowButton(closeId,
                0.f,
                true,
                [&](const ui::rect& r, ui::color col)
                {
                    const vec2 c{r.x + r.width * .5f, r.y + r.height * .5f};
                    uiCtx.draw_line({c.x - 5.f, c.y - 5.f}, {c.x + 5.f, c.y + 5.f}, col, 1.f);
                    uiCtx.draw_line({c.x - 5.f, c.y + 5.f}, {c.x + 5.f, c.y - 5.f}, col, 1.f);
                });

            windowButton(maxId,
                -btnW,
                false,
                [&](const ui::rect& r, ui::color col)
                {
                    const vec2 c{r.x + r.width * .5f, r.y + r.height * .5f};
                    const auto box = [&](f32 ox, f32 oy, f32 size)
                    {
                        const f32 l = c.x + ox, t0 = c.y + oy, rr = l + size, b = t0 + size;
                        uiCtx.draw_line({l, t0}, {rr, t0}, col, 1.f);
                        uiCtx.draw_line({rr, t0}, {rr, b}, col, 1.f);
                        uiCtx.draw_line({rr, b}, {l, b}, col, 1.f);
                        uiCtx.draw_line({l, b}, {l, t0}, col, 1.f);
                    };

                    if (m_isMaximized)
                    {
                        box(-4.f, -2.f, 7.f);
                        uiCtx.draw_line({c.x - 2.f, c.y - 4.f}, {c.x + 5.f, c.y - 4.f}, col, 1.f);
                        uiCtx.draw_line({c.x + 5.f, c.y - 4.f}, {c.x + 5.f, c.y + 3.f}, col, 1.f);
                    }
                    else
                    {
                        box(-5.f, -5.f, 10.f);
                    }

                    m_maxButtonMin = {u32(max(0.f, r.x)), u32(max(0.f, r.y))};
                    m_maxButtonMax = {u32(max(0.f, r.x + r.width)), u32(max(0.f, r.y + r.height))};
                });

            windowButton(minId,
                -2.f * btnW,
                false,
                [&](const ui::rect& r, ui::color col)
                {
                    const vec2 c{r.x + r.width * .5f, r.y + r.height * .5f};
                    uiCtx.draw_line({c.x - 5.f, c.y + .5f}, {c.x + 5.f, c.y + .5f}, col, 1.f);
                });
        }

        if (uiCtx.was_clicked(minId))
        {
            m_lastEvent = editor_window_event::minimize;
        }
        else if (uiCtx.was_clicked(maxId))
        {
            m_lastEvent = m_isMaximized ? editor_window_event::restore : editor_window_event::maximize;
        }
        else if (uiCtx.was_clicked(closeId))
        {
            m_lastEvent = editor_window_event::close;
        }

        ui::rect endRect{};
        ui::rect minRect{};
        if (uiCtx.get_last_frame_rect(endId, endRect) && uiCtx.get_last_frame_rect(minId, minRect))
        {
            m_draggableAreaMin = {u32(max(0.f, endRect.x + 8.f)), 0u};
            m_draggableAreaMax = {u32(max(0.f, minRect.x)), u32(barHeight)};
        }

        // Open the dock area below the menu bar + scene toolbar
        shell->begin_dock_area(barHeight + toolbarHeight);

        return true;
    }

    editor_window_event editor_window::get_last_window_event() const
    {
        return m_lastEvent;
    }

    bool editor_window::is_draggable_space(const vec2u& position) const
    {
        return position.x >= m_draggableAreaMin.x && position.x <= m_draggableAreaMax.x &&
            position.y >= m_draggableAreaMin.y && position.y <= m_draggableAreaMax.y;
    }

    bool editor_window::is_maximize_button(const vec2u& position) const
    {
        return position.x >= m_maxButtonMin.x && position.x < m_maxButtonMax.x && position.y >= m_maxButtonMin.y &&
            position.y < m_maxButtonMax.y;
    }

    void editor_window::set_is_maximized(bool isMaximized)
    {
        m_isMaximized = isMaximized;
    }
}
