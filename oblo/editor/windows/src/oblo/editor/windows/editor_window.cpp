#include <oblo/editor/windows/editor_window.hpp>

#include <oblo/core/debug.hpp>
#include <oblo/core/formatters/uuid_formatter.hpp>
#include <oblo/editor/service_context.hpp>
#include <oblo/editor/services/asset_editor_manager.hpp>
#include <oblo/editor/ui/ui_shell.hpp>
#include <oblo/editor/window_manager.hpp>
#include <oblo/editor/window_update_context.hpp>
#include <oblo/editor/windows/frame_graph_window.hpp>
#include <oblo/editor/windows/metrics_window.hpp>
#include <oblo/editor/windows/options_editor.hpp>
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

        namespace u = ::oblo::ui;
        u::context& uiCtx = shell->ui();
        const u::theme& t = uiCtx.get_theme();

        constexpr f32 barHeight = 28.f;
        constexpr f32 toolbarHeight = 28.f;

        const u::layout_id barId = uiCtx.make_id("main_bar");
        const u::layout_id endId = uiCtx.make_id("main_bar_menus_end");
        const u::layout_id minId = uiCtx.make_id("wnd_min");
        const u::layout_id maxId = uiCtx.make_id("wnd_max");
        const u::layout_id closeId = uiCtx.make_id("wnd_close");

        {
            auto root = u::container_builder{}
                            .id(barId)
                            .direction(u::layout_direction::left_to_right)
                            .width(u::percent_size(1.f))
                            .height(u::fixed_size(barHeight))
                            .background_color(t.panelBg)
                            .padding({10.f, 0.f, 0.f, 0.f})
                            .gap(2.f)
                            .align_y(u::alignment_y::center)
                            .build(uiCtx.get_layout());

            // App icon
            const u::layout_id iconId = uiCtx.make_id("app_icon");
            {
                auto iconBox = u::container_builder{}
                                   .id(iconId)
                                   .width(u::fixed_size(16.f))
                                   .height(u::fixed_size(16.f))
                                   .background_color(m_appIconTex ? u::color{0.f, 0.f, 0.f, 0.f} : t.accent)
                                   .corner_radius(m_appIconTex ? 0.f : 3.f)
                                   .build(uiCtx.get_layout());
            }

            if (m_appIconTex)
            {
                u::rect iconRect{};
                if (uiCtx.get_last_frame_rect(iconId, iconRect))
                {
                    u::draw_command iconCmd{};
                    iconCmd.kind = u::draw_command_kind::textured_rect;
                    iconCmd.fill = {1.f, 1.f, 1.f, 1.f};
                    iconCmd.texturedRect = {
                        .bounds = iconRect,
                        .uvRect = {0.f, 0.f, 1.f, 1.f},
                        .texture = m_appIconTex,
                    };
                    uiCtx.add_draw_command(iconCmd, 5.f);
                }
            }

            {
                auto sp = u::container_builder{}.width(u::fixed_size(6.f)).height(u::fixed_size(1.f)).build(uiCtx.get_layout());
            }

            const u::layout_id fileId = uiCtx.make_id("menu_file");
            const u::layout_id windowsId = uiCtx.make_id("menu_windows");
            const u::layout_id devId = uiCtx.make_id("menu_dev");

            if (u::begin_menu(uiCtx, fileId, "File"_hsv))
            {
                const uuid sceneAssetId = find_scene_asset(m_assetEditorManager);

                if (u::menu_item(uiCtx, uiCtx.make_id("save_scene"), "Save Scene"_hsv) && !sceneAssetId.is_nil())
                {
                    if (!m_assetEditorManager->save_asset(ctx.windowManager, sceneAssetId))
                    {
                        log::error("Failed to save scene {}", sceneAssetId);
                    }

                    u::close_popup(uiCtx, fileId);
                }

                u::end_menu(uiCtx);
            }

            if (u::begin_menu(uiCtx, windowsId, "Windows"_hsv))
            {
                if (u::menu_item(uiCtx, uiCtx.make_id("w_viewport"), "Viewport"_hsv))
                {
                    const uuid sceneAssetId = find_scene_asset(m_assetEditorManager);

                    if (!sceneAssetId.is_nil())
                    {
                        if (const auto h = m_assetEditorManager->get_asset_window(sceneAssetId))
                        {
                            ctx.windowManager.create_child_window<viewport>(h);
                        }
                    }

                    u::close_popup(uiCtx, windowsId);
                }

                if (u::menu_item(uiCtx, uiCtx.make_id("w_options"), "Options"_hsv))
                {
                    ctx.windowManager.create_child_window<options_editor>(ctx.windowHandle);
                    u::close_popup(uiCtx, windowsId);
                }

                u::end_menu(uiCtx);
            }

            if (u::begin_menu(uiCtx, devId, "Dev"_hsv))
            {
                if (u::menu_item(uiCtx, uiCtx.make_id("d_fg"), "Frame Graph"_hsv))
                {
                    ctx.windowManager.create_child_window<frame_graph_window>(ctx.windowHandle,
                        window_flags::unique_sibling,
                        {});
                    u::close_popup(uiCtx, devId);
                }

                if (u::menu_item(uiCtx, uiCtx.make_id("d_metrics"), "Metrics Monitor"_hsv))
                {
                    ctx.windowManager.create_child_window<metrics_window>(ctx.windowHandle,
                        window_flags::unique_sibling,
                        {});
                    u::close_popup(uiCtx, devId);
                }

                if (auto* const renderer = ctx.services.find<oblo::renderer>())
                {
                    const bool profiling = renderer->is_profiling_enabled();

                    if (u::menu_item(uiCtx, uiCtx.make_id("d_gpu_prof"), "GPU profiling"_hsv, {}, profiling))
                    {
                        renderer->set_profiling_enabled(!profiling);
                        u::close_popup(uiCtx, devId);
                    }

                    if (u::menu_item(uiCtx, uiCtx.make_id("d_gi"), "Reset GI"_hsv))
                    {
                        renderer->get_frame_graph().push_event(gi_reset_event{});
                        u::close_popup(uiCtx, devId);
                    }

                    if (u::menu_item(uiCtx, uiCtx.make_id("d_copy_fg"), "Copy frame graph to clipboard"_hsv))
                    {
                        std::stringstream ss;
                        renderer->get_frame_graph().write_dot(ss);
                        uiCtx.set_clipboard_text(ss.str());
                        u::close_popup(uiCtx, devId);
                    }
                }

                u::end_menu(uiCtx);
            }

            {
                auto marker = u::container_builder{}
                                  .id(endId)
                                  .width(u::fixed_size(1.f))
                                  .height(u::fixed_size(1.f))
                                  .build(uiCtx.get_layout());
            }

            constexpr f32 btnW = 40.f;

            const auto windowButton = [&](u::layout_id id, f32 offsetX, bool danger)
            {
                const bool hov = uiCtx.is_hovered(id);
                const u::color hoverBg = danger ? u::color{0.78f, 0.17f, 0.17f, 1.f} : t.frameBgHovered;

                auto b = u::container_builder{}
                             .id(id)
                             .width(u::fixed_size(btnW))
                             .height(u::fixed_size(barHeight))
                             .background_color(hov ? hoverBg : u::color{0.f, 0.f, 0.f, 0.f})
                             .floating({
                                 .anchorId = barId,
                                 .anchorPoint = u::alignment::top_right(),
                                 .selfPoint = u::alignment::top_right(),
                                 .offset = {offsetX, 0.f},
                                 .zIndex = 10.f,
                             })
                             .build(uiCtx.get_layout());
            };

            windowButton(closeId, 0.f, true);
            windowButton(maxId, -btnW, false);
            windowButton(minId, -2.f * btnW, false);
        }

        const auto glyphColor = [&](u::layout_id id)
        { return uiCtx.is_hovered(id) ? u::color{1.f, 1.f, 1.f, 1.f} : t.text; };

        u::rect r{};

        if (uiCtx.get_last_frame_rect(minId, r))
        {
            const vec2 c{r.x + r.width * .5f, r.y + r.height * .5f};
            uiCtx.draw_line({c.x - 5.f, c.y + .5f}, {c.x + 5.f, c.y + .5f}, glyphColor(minId), 1.f, 60.f);
        }

        if (uiCtx.get_last_frame_rect(maxId, r))
        {
            const vec2 c{r.x + r.width * .5f, r.y + r.height * .5f};
            const u::color col = glyphColor(maxId);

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

            m_maxButtonMin = {u32(max(0.f, r.x)), u32(max(0.f, r.y))};
            m_maxButtonMax = {u32(max(0.f, r.x + r.width)), u32(max(0.f, r.y + r.height))};
        }

        if (uiCtx.get_last_frame_rect(closeId, r))
        {
            const vec2 c{r.x + r.width * .5f, r.y + r.height * .5f};
            const u::color col = glyphColor(closeId);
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

        u::rect endRect{};
        u::rect minRect{};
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
