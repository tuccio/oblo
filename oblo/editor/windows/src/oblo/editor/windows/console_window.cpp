#include <oblo/editor/windows/console_window.hpp>

#include <oblo/core/array_size.hpp>
#include <oblo/core/flags.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/core/unordered_set.hpp>
#include <oblo/core/utility.hpp>
#include <oblo/editor/service_context.hpp>
#include <oblo/editor/services/log_queue.hpp>
#include <oblo/editor/ui/constants.hpp>
#include <oblo/editor/ui/editor_theme.hpp>
#include <oblo/editor/ui/ui_shell.hpp>
#include <oblo/editor/window_update_context.hpp>

namespace oblo::editor
{
    namespace
    {
        constexpr f32 g_filterWidth = 240.f;
        constexpr f32 g_badgeWidth = 52.f;
        constexpr f32 g_dotSize = 6.f;

        constexpr u32 g_severityCount = 4;

        constexpr string_view g_severityLabels[g_severityCount]{
            "[DEBUG] ",
            "[INFO]  ",
            "[WARN]  ",
            "[ERROR] ",
        };

        constexpr hashed_string_view g_severityNames[g_severityCount]{
            "Debug"_hsv,
            "Info"_hsv,
            "Warn"_hsv,
            "Error"_hsv,
        };

        constexpr ui::color g_severityColors[g_severityCount]{
            colors::blue,   // Debug
            colors::green,  // Info
            colors::yellow, // Warn
            colors::red,    // Error
        };
    }

    class console_window::state
    {
    public:
        char filterBuf[256]{};
        u32 filterLen{0};
        flags<log::severity, g_severityCount> disabledSeverities{};
        unordered_set<u32> selectedMessages{};
        dynamic_array<u32> filteredIndices{};
        bool copyRequested{};
        bool clearRequested{};
        bool focused{};
        usize clearOffset{0};
        usize lastSelectedIdx{usize(-1)};
    };

    console_window::console_window() = default;

    console_window::~console_window() = default;

    void console_window::init(const window_update_context& ctx)
    {
        m_logQueue = ctx.services.find<const log_queue>();
        OBLO_ASSERT(m_logQueue);

        m_state = allocate_unique<state>();
    }

    bool console_window::update(const window_update_context& ctx)
    {
        bool open{true};

        auto* const shell = ctx.services.find<ui_shell>();
        if (!shell)
        {
            return open;
        }

        if (shell->begin_panel("console"_hsv, "Console", &open, ui::dock_zone::bottom))
        {
            ui::context& u = shell->ui();
            const auto& messages = m_logQueue->get_messages();

            const ui::theme& th = u.get_theme();
            const ui::rect panelRect = shell->current_panel_rect();

            if (u.mouse_clicked_this_frame(mouse_key::left) || u.mouse_clicked_this_frame(mouse_key::right))
            {
                m_state->focused = panelRect.contains(u.mouse_position());
            }

            if (m_state->clearRequested)
            {
                m_state->clearRequested = false;
                m_state->clearOffset = messages.size();
                m_state->selectedMessages.clear();
                m_state->lastSelectedIdx = usize(-1);
            }

            const usize baseOffset = min(m_state->clearOffset, messages.size());

            u32 severityCounts[g_severityCount]{};
            for (usize i = baseOffset; i < messages.size(); ++i)
            {
                ++severityCounts[min(u32(messages[i].severity), g_severityCount - 1u)];
            }

            {
                auto root = ui::panel(u,
                    u.make_id("console_root"),
                    {
                        .backgroundColor = th.panelBg,
                        .cornerRadius = 0.f,
                        .padding = {8.f, 8.f, 6.f, 6.f},
                        .direction = ui::layout_direction::top_to_bottom,
                        .gap = 6.f,
                        .width = ui::percent_size(1.f),
                        .height = ui::percent_size(1.f),
                    });

                ui::layout_id filterId{};

                // Toolbar: filter input, Copy, severity toggle pills with counts, Auto-scroll pill
                {
                    const ui::layout_id barId = u.make_id("toolbar");
                    auto bar = ui::panel(u,
                        barId,
                        {
                            .backgroundColor = th.panelBg,
                            .cornerRadius = 0.f,
                            .padding = {2.f, 2.f, 2.f, 6.f},
                            .direction = ui::layout_direction::left_to_right,
                            .gap = 6.f,
                            .width = ui::percent_size(1.f),
                            .height = ui::fit_size(),
                            .alignment = ui::alignment::center_left(),
                        });

                    filterId = u.make_id("filter");
                    ui::filter_input(u,
                        filterId,
                        m_state->filterBuf,
                        m_state->filterLen,
                        array_size32(m_state->filterBuf) - 1,
                        "Filter logs..."_hsv,
                        {.width = ui::fixed_size(g_filterWidth)});

                    string_builder pillText;
                    {
                        const ui::id_scope pillScope{u, "severity_pills"};
                        for (u32 s = 0; s < g_severityCount; ++s)
                        {
                            const auto sev = log::severity(s);
                            const bool enabled = !m_state->disabledSeverities.contains(sev);
                            const ui::layout_id pillId = u.make_id(s);
                            const bool hov = u.is_hovered(pillId);
                            const ui::color sevCol = g_severityColors[s];

                            const ui::color bg = enabled
                                ? ui::color{sevCol.r, sevCol.g, sevCol.b, hov ? 0.22f : g_editorTheme.subtleTintAlpha}
                                : (hov ? th.hoverOverlay : ui::color{0.f, 0.f, 0.f, 0.f});

                            {
                                auto pill = ui::container_builder{}
                                                .id(pillId)
                                                .direction(ui::layout_direction::left_to_right)
                                                .width(ui::fit_size())
                                                .height(ui::fit_size())
                                                .background_color(bg)
                                                .border_color(enabled ? ui::color{sevCol.r, sevCol.g, sevCol.b, 0.35f}
                                                                      : th.border)
                                                .border_width(1.f)
                                                .corner_radius(6.f)
                                                .padding({8.f, 8.f, 3.f, 3.f})
                                                .gap(5.f)
                                                .align_y(ui::alignment_y::center)
                                                .build(u.get_layout());

                                {
                                    auto dot = ui::container_builder{}
                                                   .width(ui::fixed_size(g_dotSize))
                                                   .height(ui::fixed_size(g_dotSize))
                                                   .background_color(enabled ? sevCol : th.textDisabled)
                                                   .corner_radius(g_dotSize * 0.5f)
                                                   .build(u.get_layout());
                                }

                                pillText.clear().format("{} {}",
                                    g_severityNames[s].as<string_view>(),
                                    severityCounts[s]);
                                ui::label(u,
                                    {},
                                    hashed_string_view{pillText.view()},
                                    {
                                        .textColor = enabled ? th.text : th.textDisabled,
                                        .padding = {0.f, 0.f, 0.f, 0.f},
                                    });
                            }

                            if (u.was_clicked(pillId))
                            {
                                if (enabled)
                                {
                                    m_state->disabledSeverities.set(sev);
                                }
                                else
                                {
                                    m_state->disabledSeverities.unset(sev);
                                }
                            }
                        }
                    }

                    {
                        const ui::layout_id autoId = u.make_id("autoscroll");
                        const bool hov = u.is_hovered(autoId);
                        const ui::color bg = m_autoScroll
                            ? ui::color{th.accent.r, th.accent.g, th.accent.b, hov ? 0.24f : 0.16f}
                            : (hov ? ui::color{1.f, 1.f, 1.f, 0.05f} : ui::color{0.f, 0.f, 0.f, 0.f});
                        {
                            auto pill =
                                ui::container_builder{}
                                    .id(autoId)
                                    .width(ui::fit_size())
                                    .height(ui::fit_size())
                                    .background_color(bg)
                                    .border_color(m_autoScroll ? ui::color{th.accent.r, th.accent.g, th.accent.b, 0.4f}
                                                               : th.border)
                                    .border_width(1.f)
                                    .corner_radius(6.f)
                                    .padding({8.f, 8.f, 3.f, 3.f})
                                    .build(u.get_layout());

                            ui::label(u,
                                {},
                                "Auto-scroll"_hsv,
                                {
                                    .textColor = m_autoScroll ? th.text : th.textDisabled,
                                    .padding = {0.f, 0.f, 0.f, 0.f},
                                });
                        }
                        if (u.was_clicked(autoId))
                        {
                            m_autoScroll = !m_autoScroll;
                        }
                    }

                    {
                        const ui::layout_id clearId = u.make_id("clear");
                        const bool hov = u.is_hovered(clearId);
                        const ui::color bg = hov ? th.hoverOverlay : ui::color{0.f, 0.f, 0.f, 0.f};
                        {
                            auto pill = ui::container_builder{}
                                            .id(clearId)
                                            .width(ui::fit_size())
                                            .height(ui::fit_size())
                                            .background_color(bg)
                                            .border_color(th.border)
                                            .border_width(1.f)
                                            .corner_radius(6.f)
                                            .padding({8.f, 8.f, 3.f, 3.f})
                                            .build(u.get_layout());

                            ui::label(u,
                                {},
                                "Clear"_hsv,
                                {
                                    .textColor = th.text,
                                    .padding = {0.f, 0.f, 0.f, 0.f},
                                });
                        }
                        if (u.was_clicked(clearId))
                        {
                            m_state->clearRequested = true;
                        }
                    }

                    ui::rect barRect{};
                    if (u.get_last_frame_rect(barId, barRect))
                    {
                        ui::draw_command hairline{};
                        hairline.kind = ui::draw_command_kind::rect;
                        hairline.fill = th.border;
                        hairline.rect = {.bounds = {barRect.x, barRect.y + barRect.height - 1.f, barRect.width, 1.f}};
                        u.add_draw_command(hairline);
                    }
                }

                // Scrollable log list (tail up to 500 matching messages for snappy performance)
                {
                    const ui::layout_id scrollId = u.make_id("log_scroll");

                    // Disable auto-scroll when the user scrolls up manually
                    ui::rect scrollBounds{};
                    if (m_autoScroll && u.get_last_frame_rect(scrollId, scrollBounds) &&
                        scrollBounds.contains(u.mouse_position()) && u.mouse_wheel().y > 0.f)
                    {
                        m_autoScroll = false;
                    }

                    if (m_autoScroll && !messages.empty())
                    {
                        // scroll_area clamps the offset to the content size computed last frame.
                        u.set_scroll_offset(scrollId, {0.f, 1e6f});
                    }

                    auto scroll = ui::scroll_area(u,
                        scrollId,
                        {.gap = 1.f, .width = ui::percent_size(1.f), .height = ui::fill_size()});

                    const string_view filterView{m_state->filterBuf, m_state->filterLen};
                    m_state->filteredIndices.clear();
                    for (usize i = baseOffset; i < messages.size(); ++i)
                    {
                        const auto& msg = messages[i];
                        if (m_state->disabledSeverities.contains(msg.severity))
                        {
                            continue;
                        }

                        if (!contains_icase(msg.content, filterView))
                        {
                            continue;
                        }

                        m_state->filteredIndices.push_back(u32(i));
                    }

                    if ((m_state->focused || panelRect.contains(u.mouse_position())) && u.primary_mod_down())
                    {
                        if (u.key_pressed_this_frame(keyboard_key::f) &&
                            (!u.want_capture_keyboard() || u.is_text_input_focused(filterId)))
                        {
                            u.focus_text_input(filterId, true);
                        }
                        else if (!u.want_capture_keyboard())
                        {
                            if (u.key_pressed_this_frame(keyboard_key::a))
                            {
                                m_state->selectedMessages.clear();
                                for (const u32 idx : m_state->filteredIndices)
                                {
                                    m_state->selectedMessages.insert(idx);
                                }
                                m_state->lastSelectedIdx = m_state->filteredIndices.empty()
                                    ? usize(-1)
                                    : usize(m_state->filteredIndices.back());
                            }
                            else if (u.key_pressed_this_frame(keyboard_key::c))
                            {
                                m_state->copyRequested = true;
                            }
                        }
                    }

                    constexpr usize maxVisibleMessages = 500;
                    const u32 totalFiltered = m_state->filteredIndices.size32();
                    const u32 displayStart =
                        totalFiltered > maxVisibleMessages ? totalFiltered - u32(maxVisibleMessages) : 0u;

                    ui::rect scrollRect{};
                    const f32 scrollW =
                        u.get_last_frame_rect(scrollId, scrollRect) ? scrollRect.width : panelRect.width;
                    // Leave room for badge, row padding, gap, and vertical scrollbar.
                    const f32 wrapWidth = max(60.f, scrollW - g_badgeWidth - 6.f * 2.f - 8.f - 18.f);

                    dynamic_array<string_view> wrappedLines;
                    const ui::font_state currentFont = u.get_current_font();
                    const ui::id_scope rowsScope{u, "log_rows"};

                    for (u32 displayIdx = displayStart; displayIdx < totalFiltered; ++displayIdx)
                    {
                        const usize i = m_state->filteredIndices[displayIdx];
                        const auto& msg = messages[i];
                        const u32 sevIdx = min(u32(msg.severity), g_severityCount - 1u);
                        const auto rowId = u.make_id(u32(i));
                        const bool selected = m_state->selectedMessages.contains(u32(i));
                        const bool hoveredRow = u.is_hovered(rowId);

                        ui::color rowBg{0.f, 0.f, 0.f, 0.f};

                        if (selected)
                        {
                            rowBg = {th.accent.r, th.accent.g, th.accent.b, th.selectionAlpha};
                        }
                        else if (hoveredRow)
                        {
                            rowBg = th.hoverOverlay;
                        }
                        else if (displayIdx % 2 == 1)
                        {
                            rowBg = th.rowAltBg;
                        }

                        const ui::color sevCol = g_severityColors[sevIdx];

                        ui::wrap_text_lines(u.get_layout(),
                            msg.content,
                            currentFont.font,
                            currentFont.fontSize,
                            wrapWidth,
                            wrappedLines);

                        {
                            auto row = ui::container_builder{}
                                           .id(rowId)
                                           .direction(ui::layout_direction::left_to_right)
                                           .width(ui::percent_size(1.f))
                                           .height(ui::fit_size())
                                           .background_color(rowBg)
                                           .corner_radius(4.f)
                                           .padding({6.f, 6.f, 2.f, 2.f})
                                           .gap(8.f)
                                           .align_y(ui::alignment_y::top)
                                           .build(u.get_layout());

                            {
                                auto badge =
                                    ui::container_builder{}
                                        .width(ui::fixed_size(g_badgeWidth))
                                        .height(ui::fit_size())
                                        .background_color({sevCol.r, sevCol.g, sevCol.b, g_editorTheme.subtleTintAlpha})
                                        .corner_radius(g_editorTheme.smallCornerRadius)
                                        .padding({4.f, 4.f, 1.f, 1.f})
                                        .align(ui::alignment::center())
                                        .build(u.get_layout());

                                ui::label(u,
                                    {},
                                    g_severityNames[sevIdx],
                                    {
                                        .textColor = sevCol,
                                        .padding = {0.f, 0.f, 0.f, 0.f},
                                    });
                            }

                            {
                                auto textCol = ui::container_builder{}
                                                   .direction(ui::layout_direction::top_to_bottom)
                                                   .width(ui::fill_size())
                                                   .height(ui::fit_size())
                                                   .gap(1.f)
                                                   .build(u.get_layout());

                                for (const string_view line : wrappedLines)
                                {
                                    ui::label(u,
                                        {},
                                        hashed_string_view{line},
                                        {
                                            .textColor = th.text,
                                            .padding = {0.f, 0.f, 0.f, 0.f},
                                        });
                                }
                            }
                        }

                        if (u.right_pressed_id() == rowId)
                        {
                            if (!m_state->selectedMessages.contains(u32(i)))
                            {
                                m_state->selectedMessages.clear();
                                m_state->selectedMessages.insert(u32(i));
                                m_state->lastSelectedIdx = i;
                            }
                            ui::open_popup(u, u.make_id("console_ctx"));
                        }

                        if (u.was_clicked(rowId))
                        {
                            const bool primaryMod = u.primary_mod_down();
                            const bool shiftMod =
                                u.key_down(keyboard_key::left_shift) || u.key_down(keyboard_key::right_shift);

                            if (shiftMod && m_state->lastSelectedIdx != usize(-1))
                            {
                                const usize lo = min(m_state->lastSelectedIdx, i);
                                const usize hi = max(m_state->lastSelectedIdx, i);
                                if (!primaryMod)
                                {
                                    m_state->selectedMessages.clear();
                                }
                                for (usize k = lo; k <= hi; ++k)
                                {
                                    m_state->selectedMessages.insert(u32(k));
                                }
                            }
                            else if (primaryMod)
                            {
                                if (m_state->selectedMessages.contains(u32(i)))
                                {
                                    m_state->selectedMessages.erase(u32(i));
                                }
                                else
                                {
                                    m_state->selectedMessages.insert(u32(i));
                                }
                                m_state->lastSelectedIdx = i;
                            }
                            else
                            {
                                m_state->selectedMessages.clear();
                                m_state->selectedMessages.insert(u32(i));
                                m_state->lastSelectedIdx = i;
                            }
                        }
                    }
                }

                if (m_state->copyRequested)
                {
                    m_state->copyRequested = false;

                    string_builder copy;

                    if (!m_state->selectedMessages.empty())
                    {
                        for (usize i = baseOffset; i < messages.size(); ++i)
                        {
                            if (!m_state->selectedMessages.contains(u32(i)))
                            {
                                continue;
                            }

                            const auto& msg = messages[i];
                            const u32 sevIdx = min(u32(msg.severity), g_severityCount - 1u);

                            if (copy.size() > 0)
                            {
                                copy.append("\n");
                            }

                            copy.append(g_severityLabels[sevIdx]).append(msg.content);
                        }
                    }
                    else
                    {
                        for (const u32 idx : m_state->filteredIndices)
                        {
                            const auto& msg = messages[idx];
                            const u32 sevIdx = min(u32(msg.severity), g_severityCount - 1u);

                            if (copy.size() > 0)
                            {
                                copy.append("\n");
                            }

                            copy.append(g_severityLabels[sevIdx]).append(msg.content);
                        }
                    }

                    if (copy.size() > 0)
                    {
                        u.set_clipboard_text(copy.view());
                    }
                }

                const ui::layout_id ctxMenuId = u.make_id("console_ctx");
                if (ui::begin_popup(u, ctxMenuId, u.mouse_click_position(mouse_key::right)))
                {
                    if (ui::menu_item(u, u.make_id("ctx_copy"), "Copy"_hsv))
                    {
                        m_state->copyRequested = true;
                        ui::close_popup(u, ctxMenuId);
                    }
                    if (ui::menu_item(u, u.make_id("ctx_clear"), "Clear"_hsv))
                    {
                        m_state->clearRequested = true;
                        ui::close_popup(u, ctxMenuId);
                    }
                    ui::end_popup(u);
                }
            }

            shell->end_panel();
        }

        if (!open)
        {
            shell->remove_panel("console"_hsv);
        }

        return open;
    }
}
