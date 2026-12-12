#include <oblo/editor/windows/editor_window.hpp>

#include <oblo/app/imgui_texture.hpp>
#include <oblo/core/debug.hpp>
#include <oblo/core/formatters/uuid_formatter.hpp>
#include <oblo/editor/service_context.hpp>
#include <oblo/editor/services/asset_editor_manager.hpp>
#include <oblo/editor/ui/constants.hpp>
#include <oblo/editor/window_manager.hpp>
#include <oblo/editor/window_update_context.hpp>
#include <oblo/editor/windows/demo_window.hpp>
#include <oblo/editor/windows/frame_graph_window.hpp>
#include <oblo/editor/windows/metrics_window.hpp>
#include <oblo/editor/windows/options_editor.hpp>
#include <oblo/editor/windows/style_window.hpp>
#include <oblo/editor/windows/viewport.hpp>
#include <oblo/ui/ui.hpp>
#include <oblo/log/log.hpp>
#include <oblo/renderer/events/gi_reset_event.hpp>
#include <oblo/renderer/graph/frame_graph.hpp>
#include <oblo/renderer/renderer.hpp>

#include <IconsFontAwesome6.h>

#include <imgui.h>
#include <imgui_internal.h>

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
                // Either we need to adjust the dependencies, or this should be some sort of extension point
                constexpr uuid sceneAssetType = "9d257a82-a911-43c8-b8fb-1babd7117620"_uuid;
                sceneAssetId = assetEditorManager->find_unique_asset_editor(sceneAssetType);
            }

            return sceneAssetId;
        }
    }

    void editor_window::init(const window_update_context& ctx)
    {
        m_assetEditorManager = ctx.services.find<asset_editor_manager>();

        // Reference to $oblo/logo/logo_16
        constexpr resource_ref<texture> logo16{"a4bd2040-ab3e-13d5-a632-a5165705279d"_uuid};
        m_appIconId = imgui::add_image(logo16);

        m_frameGraph = ctx.services.find<frame_graph>();

        if (m_frameGraph)
        {
            m_uiHost.init(*m_frameGraph);
        }
    }

    editor_window::~editor_window()
    {
        if (m_frameGraph)
        {
            m_uiHost.shutdown(*m_frameGraph);
        }
    }

    bool editor_window::update(const window_update_context& ctx)
    {
        auto* const mainViewport = ImGui::GetMainViewport();

        m_lastEvent = editor_window_event::none;

        constexpr ImGuiDockNodeFlags dockspaceFlags = ImGuiDockNodeFlags_None;

        auto& style = ImGui::GetStyle();
        (void) style;

        // We are using the ImGuiWindowFlags_NoDocking flag to make the parent window not dockable into,
        // because it would be confusing to have two docking targets within each others.
        ImGuiWindowFlags windowFlags = ImGuiWindowFlags_NoDocking;

        const ImGuiViewport* imguiViewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(imguiViewport->WorkPos);
        ImGui::SetNextWindowSize(imguiViewport->WorkSize);
        ImGui::SetNextWindowViewport(imguiViewport->ID);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);

        windowFlags |= ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize |
            ImGuiWindowFlags_NoMove;

        windowFlags |= ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus;

        // When using ImGuiDockNodeFlags_PassthruCentralNode, DockSpace() will render our background
        // and handle the pass-thru hole, so we ask Begin() to not render a background.
        if constexpr (dockspaceFlags & ImGuiDockNodeFlags_PassthruCentralNode)
            windowFlags |= ImGuiWindowFlags_NoBackground;

        // Important: note that we proceed even if Begin() returns false (aka window is collapsed).
        // This is because we want to keep our DockSpace() active. If a DockSpace() is inactive,
        // all active windows docked into it will lose their parent and become undocked.
        // We cannot preserve the docking relationship between an active window and an inactive docking, otherwise
        // any change of dockspace/settings would lead to windows being stuck in limbo and never being visible.
        // if (!opt_padding)
        // {
        // }

        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));

        ImGui::Begin("##editor_dockspace", nullptr, windowFlags);

        // if (!opt_padding)
        // {
        //     ImGui::PopStyleVar();
        // }

        // if (opt_fullscreen)
        // {
        // Pop ImGuiStyleVar_WindowPadding, ImGuiStyleVar_WindowRounding and ImGuiStyleVar_WindowBorderSize
        ImGui::PopStyleVar(3);
        // }

        // Submit the DockSpace
        ImGuiID dockspace_id = ImGui::GetID("oblo_dockspace");

        ImGui::DockSpace(dockspace_id, {0.f, 0.f}, dockspaceFlags);

        ImGui::End();

        constexpr f32 barHeight = 28.f;
        const f32 height = barHeight;

        constexpr ImGuiWindowFlags flags =
            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground;

        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);

        // Reserves the top of the work area; the actual bar is drawn by oblo::ui in an overlay window below.
        if (ImGui::BeginViewportSideBar("##main_menu", mainViewport, ImGuiDir_Up, height, flags))
        {
        }

        ImGui::End();

        draw_main_bar(ctx, mainViewport->Pos.x, mainViewport->Pos.y, mainViewport->Size.x, barHeight);

        ImGui::PopStyleVar();

        return true;
    }

    void editor_window::draw_main_bar(const window_update_context& ctx, f32 x, f32 y, f32 width, f32 barHeight)
    {

        if (!m_frameGraph)
        {
            return;
        }

        // The overlay grows while a menu is open so popups have room to render, then shrinks back so it
        // doesn't steal input from the docked windows below.
        const f32 overlayHeight = m_menuOpenLastFrame ? 480.f : barHeight;

        ImGui::SetNextWindowPos({x, y});
        ImGui::SetNextWindowSize({width, overlayHeight});
        ImGui::SetNextWindowViewport(ImGui::GetMainViewport()->ID);

        constexpr ImGuiWindowFlags overlayFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoBackground |
            ImGuiWindowFlags_NoNavFocus | ImGuiWindowFlags_NoScrollWithMouse;

        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{});
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);

        if (ImGui::Begin("##main_bar_overlay", nullptr, overlayFlags))
        {
            const f32 originX = ImGui::GetCursorScreenPos().x - x;

            if (m_uiHost.begin_frame(ImGui::GetIO().DeltaTime))
            {
                ui::context& uiCtx = m_uiHost.ui();
                const ui::theme& t = uiCtx.get_theme();

                bool anyMenuOpen = false;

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
                                    .gap(2.f)
                                    .align_y(ui::alignment_y::center)
                                    .build(uiCtx.get_layout());

                    // Spacer reserving room for the app icon drawn on top of the UI image
                    {
                        auto iconSpacer = ui::container_builder{}
                                              .width(ui::fixed_size(32.f))
                                              .height(ui::fixed_size(barHeight))
                                              .build(uiCtx.get_layout());
                    }

                    const ui::layout_id fileId = uiCtx.make_id("menu_file");
                    const ui::layout_id windowsId = uiCtx.make_id("menu_windows");
                    const ui::layout_id devId = uiCtx.make_id("menu_dev");

                    anyMenuOpen = uiCtx.is_popup_open(fileId) || uiCtx.is_popup_open(windowsId) ||
                        uiCtx.is_popup_open(devId);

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

                    if (ui::begin_menu(uiCtx, windowsId, "Windows"_hsv))
                    {
                        if (ui::menu_item(uiCtx, uiCtx.make_id("w_viewport"), "Viewport"_hsv))
                        {
                            const uuid sceneAssetId = find_scene_asset(m_assetEditorManager);

                            if (!sceneAssetId.is_nil())
                            {
                                if (const auto h = m_assetEditorManager->get_asset_window(sceneAssetId))
                                {
                                    ctx.windowManager.create_child_window<viewport>(h);
                                }
                            }

                            ui::close_popup(uiCtx, windowsId);
                        }

                        if (ui::menu_item(uiCtx, uiCtx.make_id("w_options"), "Options"_hsv))
                        {
                            ctx.windowManager.create_child_window<options_editor>(ctx.windowHandle);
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

                        if (ui::menu_item(uiCtx, uiCtx.make_id("d_metrics"), "Metrics Monitor"_hsv))
                        {
                            ctx.windowManager.create_child_window<metrics_window>(ctx.windowHandle,
                                window_flags::unique_sibling,
                                {});
                            ui::close_popup(uiCtx, devId);
                        }

                        if (ui::menu_item(uiCtx, uiCtx.make_id("d_demo"), "ImGui Demo Window"_hsv))
                        {
                            ctx.windowManager.create_child_window<demo_window>(ctx.windowHandle);
                            ui::close_popup(uiCtx, devId);
                        }

                        if (ui::menu_item(uiCtx, uiCtx.make_id("d_style"), "ImGui Style Window"_hsv))
                        {
                            ctx.windowManager.create_child_window<style_window>(ctx.windowHandle);
                            ui::close_popup(uiCtx, devId);
                        }

                        auto* const renderer = ctx.services.find<oblo::renderer>();

                        if (renderer)
                        {
                            const bool profiling = renderer->is_profiling_enabled();

                            if (ui::menu_item(uiCtx,
                                    uiCtx.make_id("d_gpu_prof"),
                                    "GPU profiling"_hsv,
                                    {},
                                    profiling))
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
                                ImGui::SetClipboardText(ss.str().data());
                                ui::close_popup(uiCtx, devId);
                            }
                        }

                        ui::end_menu(uiCtx);
                    }

                    // Marker used to find where the draggable region starts
                    {
                        auto marker = ui::container_builder{}
                                          .id(endId)
                                          .width(ui::fixed_size(1.f))
                                          .height(ui::fixed_size(1.f))
                                          .build(uiCtx.get_layout());
                    }

                    // Window controls, pinned to the right edge
                    constexpr f32 btnW = 40.f;

                    const auto windowButton = [&](ui::layout_id id, f32 offsetX, bool danger)
                    {
                        const bool hov = uiCtx.is_hovered(id);
                        const ui::color hoverBg = danger ? ui::color{0.78f, 0.17f, 0.17f, 1.f} : t.frameBgHovered;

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
                                         .zIndex = 10.f,
                                     })
                                     .build(uiCtx.get_layout());
                    };

                    windowButton(closeId, 0.f, true);
                    windowButton(maxId, -btnW, false);
                    windowButton(minId, -2.f * btnW, false);
                }

                // Window control glyphs
                const auto glyphColor = [&](ui::layout_id id)
                { return uiCtx.is_hovered(id) ? ui::color{1.f, 1.f, 1.f, 1.f} : t.text; };

                ui::rect r{};

                if (uiCtx.get_last_frame_rect(minId, r))
                {
                    const vec2 c{r.x + r.width * .5f, r.y + r.height * .5f};
                    uiCtx.draw_line({c.x - 5.f, c.y + .5f}, {c.x + 5.f, c.y + .5f}, glyphColor(minId), 1.f, 60.f);
                }

                if (uiCtx.get_last_frame_rect(maxId, r))
                {
                    const vec2 c{r.x + r.width * .5f, r.y + r.height * .5f};
                    const ui::color col = glyphColor(maxId);

                    const auto box = [&](f32 ox, f32 oy, f32 size)
                    {
                        const f32 l = c.x + ox, t0 = c.y + oy, rr = l + size, b = t0 + size;
                        uiCtx.draw_line({l, t0}, {rr, t0}, col, 1.f, 60.f);
                        uiCtx.draw_line({rr, t0}, {rr, b}, col, 1.f, 60.f);
                        uiCtx.draw_line({rr, b}, {l, b}, col, 1.f, 60.f);
                        uiCtx.draw_line({l, b}, {l, t0}, col, 1.f, 60.f);
                    };

                    if (m_isMaximized)
                    {
                        box(-4.f, -2.f, 7.f);
                        uiCtx.draw_line({c.x - 2.f, c.y - 4.f}, {c.x + 5.f, c.y - 4.f}, col, 1.f, 60.f);
                        uiCtx.draw_line({c.x + 5.f, c.y - 4.f}, {c.x + 5.f, c.y + 3.f}, col, 1.f, 60.f);
                    }
                    else
                    {
                        box(-5.f, -5.f, 10.f);
                    }
                }

                if (uiCtx.get_last_frame_rect(closeId, r))
                {
                    const vec2 c{r.x + r.width * .5f, r.y + r.height * .5f};
                    const ui::color col = glyphColor(closeId);
                    uiCtx.draw_line({c.x - 5.f, c.y - 5.f}, {c.x + 5.f, c.y + 5.f}, col, 1.f, 60.f);
                    uiCtx.draw_line({c.x - 5.f, c.y + 5.f}, {c.x + 5.f, c.y - 5.f}, col, 1.f, 60.f);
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

                // The draggable title area spans from the end of the menus to the first window button
                ui::rect endRect{};
                ui::rect minRect{};

                if (uiCtx.get_last_frame_rect(endId, endRect) && uiCtx.get_last_frame_rect(minId, minRect))
                {
                    m_draggableAreaMin = {u32(max(0.f, originX + endRect.x + 8.f)), 0u};
                    m_draggableAreaMax = {u32(max(0.f, originX + minRect.x)), u32(barHeight)};
                }

                m_menuOpenLastFrame = anyMenuOpen;

                if (uiCtx.get_last_frame_rect(maxId, r))
                {
                    m_maxButtonMin = {u32(max(0.f, originX + r.x)), u32(max(0.f, r.y))};
                    m_maxButtonMax = {u32(max(0.f, originX + r.x + r.width)), u32(max(0.f, r.y + r.height))};
                }

                m_uiHost.end_frame(*m_frameGraph);
            }

            // The app icon is drawn after the oblo::ui overlay image so it composites on top of the
            // menu bar background instead of the empty reserved area behind it.
            constexpr f32 logoSize = 16.f;
            constexpr f32 logoMargin = 8.f;

            ImGui::SetCursorPos({logoMargin, (barHeight - logoSize) * .5f});
            ImGui::Image(m_appIconId, {logoSize, logoSize});
        }

        ImGui::End();
        ImGui::PopStyleVar(3);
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