#include <oblo/editor/windows/shortcuts_window.hpp>

#include <IconsFontAwesome6.h>

#include <oblo/core/array_size.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/editor/service_context.hpp>
#include <oblo/editor/services/shortcut_registry.hpp>
#include <oblo/editor/ui/ui_shell.hpp>
#include <oblo/editor/window_update_context.hpp>
#include <oblo/input/input_event.hpp>
#include <oblo/ui/ui.hpp>

namespace oblo::editor
{
    bool shortcuts_window::init(const window_update_context& ctx)
    {
        m_shortcuts = ctx.services.find<shortcut_registry>();
        m_capturingId = {};
        m_filterBuf[0] = '\0';
        m_filterLen = 0;
        m_focusFilter = true;
        return m_shortcuts != nullptr;
    }

    bool shortcuts_window::update(const window_update_context& ctx)
    {
        bool open{true};
        auto* const shell = ctx.services.find<ui_shell>();
        if (!shell || !m_shortcuts)
        {
            return open;
        }

        if (shell->begin_panel("shortcuts"_hsv, "Shortcuts", &open, ui::dock_zone::none))
        {
            ui::context& u = shell->ui();
            const ui::theme& t = u.get_theme();

            // Handle active key-chord capture before rendering rows.
            if (!m_capturingId.empty())
            {
                if (u.key_pressed_this_frame(keyboard_key::escape))
                {
                    m_capturingId = {};
                }
                else
                {
                    const bool primaryDown = u.primary_mod_down();
                    const bool shiftDown =
                        u.key_down(keyboard_key::left_shift) || u.key_down(keyboard_key::right_shift);

                    for (u32 k = 1; k < u32(keyboard_key::enum_max); ++k)
                    {
                        const auto key = keyboard_key(k);
                        if (shortcut_registry::is_modifier_key(key))
                        {
                            continue;
                        }
                        if (u.key_pressed_this_frame(key))
                        {
                            m_shortcuts->rebind(m_capturingId,
                                {
                                    .key = key,
                                    .ctrl = primaryDown,
                                    .shift = shiftDown,
                                });
                            m_capturingId = {};
                            break;
                        }
                    }
                }
            }

            {
                auto root = ui::panel(u,
                    u.make_id("shortcuts_root"),
                    {
                        .backgroundColor = t.panelBg,
                        .cornerRadius = 0.f,
                        .padding = {8.f, 8.f, 8.f, 8.f},
                        .direction = ui::layout_direction::top_to_bottom,
                        .gap = 6.f,
                        .width = ui::percent_size(1.f),
                        .height = ui::percent_size(1.f),
                    });

                const ui::layout_id filterId = u.make_id("shortcuts_filter");
                if (m_focusFilter)
                {
                    u.focus_text_input(filterId);
                    m_focusFilter = false;
                }

                ui::filter_input(u,
                    filterId,
                    m_filterBuf,
                    m_filterLen,
                    u32(array_size(m_filterBuf) - 1),
                    "Filter shortcuts..."_hsv,
                    {.width = ui::percent_size(1.f)});

                if (ui::button(u,
                        u.make_id("shortcuts_reset_all"),
                        "Reset All to Defaults"_hsv,
                        {.width = ui::percent_size(1.f)}))
                {
                    m_shortcuts->register_defaults();
                    m_capturingId = {};
                }

                const string_view filterView{m_filterBuf, m_filterLen};
                const bool isFiltering = !filterView.empty();

                {
                    auto scroll = ui::scroll_area(u,
                        u.make_id("shortcuts_scroll"),
                        {.gap = 4.f, .width = ui::percent_size(1.f), .height = ui::fill_size()});

                    constexpr shortcut_scope scopes[] = {
                        shortcut_scope::global,
                        shortcut_scope::scene_editor,
                        shortcut_scope::viewport,
                        shortcut_scope::hierarchy,
                        shortcut_scope::material_editor,
                        shortcut_scope::node_editor,
                    };

                    const span bindings = m_shortcuts->get_all();
                    string_builder sb;

                    for (const shortcut_scope scope : scopes)
                    {
                        const string_view scopeName = shortcut_scope_name(scope);

                        bool anyInScope = false;
                        for (const auto& b : bindings)
                        {
                            if (b.scope != scope)
                            {
                                continue;
                            }
                            if (isFiltering && !contains_icase(b.id, filterView) &&
                                !contains_icase(b.display, filterView) && !contains_icase(scopeName, filterView))
                            {
                                continue;
                            }
                            anyInScope = true;
                            break;
                        }

                        if (!anyInScope)
                        {
                            continue;
                        }

                        const ui::layout_id hdrId = u.make_id(u32(hashed_string_view{scopeName}.hash()));
                        const bool expanded = isFiltering
                            ? true
                            : ui::collapsing_header(u, hdrId, hashed_string_view{scopeName}, true);

                        if (isFiltering)
                        {
                            ui::label(u, hdrId, hashed_string_view{scopeName}, {.textColor = t.textDisabled});
                        }

                        if (!expanded)
                        {
                            continue;
                        }

                        for (const auto& b : bindings)
                        {
                            if (b.scope != scope)
                            {
                                continue;
                            }
                            if (isFiltering && !contains_icase(b.id, filterView) &&
                                !contains_icase(b.display, filterView) && !contains_icase(scopeName, filterView))
                            {
                                continue;
                            }

                            const ui::id_scope idScope{u, u32(hashed_string_view{b.id}.hash())};
                            const ui::layout_id rowId = u.make_id("row");
                            auto row = ui::container_builder{}
                                           .id(rowId)
                                           .direction(ui::layout_direction::left_to_right)
                                           .width(ui::percent_size(1.f))
                                           .height(ui::fixed_size(28.f))
                                           .padding({10.f, 170.f, 2.f, 2.f})
                                           .align_y(ui::alignment_y::center)
                                           .build(u.get_layout());

                            ui::label(u,
                                u.make_id("id"),
                                hashed_string_view{b.id},
                                {.width = ui::percent_size(1.f), .ellipsis = true});

                            const bool capturing = (m_capturingId == b.id);
                            sb.clear().append(capturing ? string_view{"Press keys..."} : string_view{b.display});

                            {
                                auto rightGroup = ui::container_builder{}
                                                      .direction(ui::layout_direction::left_to_right)
                                                      .width(ui::fit_size())
                                                      .height(ui::fixed_size(22.f))
                                                      .gap(6.f)
                                                      .align_y(ui::alignment_y::center)
                                                      .floating({
                                                          .anchorId = rowId,
                                                          .anchorPoint = ui::alignment::center_right(),
                                                          .selfPoint = ui::alignment::center_right(),
                                                          .offset = {-4.f, 0.f},
                                                      })
                                                      .build(u.get_layout());

                                if (ui::button(u,
                                        u.make_id("bind"),
                                        sb.as<hashed_string_view>(),
                                        {
                                            .padding = {8.f, 8.f, 0.f, 0.f},
                                            .width = ui::fixed_size(130.f),
                                            .height = ui::fixed_size(22.f),
                                        }))
                                {
                                    m_capturingId = capturing ? string_view{} : b.id;
                                }

                                // Compact per-shortcut reset button
                                const bool modified = m_shortcuts->is_modified(b.id);
                                const ui::layout_id resetId = u.make_id("reset");
                                const bool hov = modified && u.is_hovered(resetId);
                                auto resetBtn =
                                    ui::container_builder{}
                                        .id(resetId)
                                        .width(ui::fixed_size(24.f))
                                        .height(ui::fixed_size(22.f))
                                        .background_color(hov ? t.frameBgHovered : ui::color{0.f, 0.f, 0.f, 0.f})
                                        .corner_radius(3.f)
                                        .align(ui::alignment::center())
                                        .build(u.get_layout());

                                ui::label(u,
                                    {},
                                    hashed_string_view{ICON_FA_ROTATE_LEFT},
                                    {
                                        .textColor = modified ? t.text : t.textDisabled,
                                        .padding = {},
                                    });

                                if (modified && u.was_clicked(resetId))
                                {
                                    m_shortcuts->reset_binding(b.id);
                                    if (m_capturingId == b.id)
                                    {
                                        m_capturingId = {};
                                    }
                                }
                            }
                        }
                    }
                }
            }

            shell->end_panel();
        }

        if (!open)
        {
            shell->remove_panel("shortcuts"_hsv);
        }

        return open;
    }
}
