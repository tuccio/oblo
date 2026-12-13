#include <oblo/editor/windows/console_window.hpp>

#include <oblo/core/array_size.hpp>
#include <oblo/core/flags.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/core/unordered_set.hpp>
#include <oblo/core/utility.hpp>
#include <oblo/editor/service_context.hpp>
#include <oblo/editor/services/log_queue.hpp>
#include <oblo/editor/ui/constants.hpp>
#include <oblo/editor/window_update_context.hpp>
#include <oblo/renderer/graph/frame_graph.hpp>

#include <imgui.h>

namespace oblo::editor
{
    namespace
    {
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

        // Decodes one UTF-8 codepoint at `p`, advancing `consumed`. Invalid/truncated bytes are consumed as-is.
        u32 decode_utf8(const char* p, usize remaining, usize& consumed)
        {
            const u32 b0 = static_cast<u8>(p[0]);

            usize len = 1;
            u32 cp = b0;

            if ((b0 & 0x80u) != 0x00u && (b0 & 0xE0u) == 0xC0u && remaining >= 2u)
            {
                len = 2;
                cp = (b0 & 0x1Fu) << 6 | (static_cast<u8>(p[1]) & 0x3Fu);
            }
            else if ((b0 & 0xF0u) == 0xE0u && remaining >= 3u)
            {
                len = 3;
                cp = (b0 & 0x0Fu) << 12 | (static_cast<u8>(p[1]) & 0x3Fu) << 6 | (static_cast<u8>(p[2]) & 0x3Fu);
            }
            else if ((b0 & 0xF8u) == 0xF0u && remaining >= 4u)
            {
                len = 4;
                cp = (b0 & 0x07u) << 18 | (static_cast<u8>(p[1]) & 0x3Fu) << 12 |
                    (static_cast<u8>(p[2]) & 0x3Fu) << 6 | (static_cast<u8>(p[3]) & 0x3Fu);
            }

            consumed = len;
            return cp;
        }

        u32 fold_case(u32 cp)
        {
            // ASCII case folding plus the Latin-1 supplement (covers most European accented letters).
            // Other codepoints (Cyrillic, Greek, ...) are compared as-is.
            if (cp >= 'A' && cp <= 'Z')
            {
                return cp + ('a' - 'A');
            }

            if (cp >= 0xC0u && cp <= 0xDEu && cp != 0xD7u)
            {
                return cp + 0x20u;
            }

            return cp;
        }

        bool contains_case_insensitive(string_view haystack, string_view needle)
        {
            if (needle.empty())
            {
                return true;
            }

            if (needle.size() > haystack.size())
            {
                return false;
            }

            usize needleConsumed = 0;
            const u32 firstCp = fold_case(decode_utf8(needle.data(), needle.size(), needleConsumed));

            for (usize i = 0; i < haystack.size();)
            {
                usize consumed = 0;
                const u32 cp = decode_utf8(haystack.data() + i, haystack.size() - i, consumed);

                if (fold_case(cp) == firstCp)
                {
                    // First codepoint matches; compare the rest of the needle codepoint-wise.
                    bool match = true;
                    usize h = i + consumed;
                    usize n = needleConsumed;

                    while (n < needle.size())
                    {
                        if (h >= haystack.size())
                        {
                            match = false;
                            break;
                        }

                        usize nc = 0;
                        usize hc = 0;
                        const u32 nCp = decode_utf8(needle.data() + n, needle.size() - n, nc);
                        const u32 hCp = decode_utf8(haystack.data() + h, haystack.size() - h, hc);

                        if (fold_case(nCp) != fold_case(hCp))
                        {
                            match = false;
                            break;
                        }

                        h += hc;
                        n += nc;
                    }

                    if (match)
                    {
                        return true;
                    }
                }

                i += consumed > 0u ? consumed : 1u;
            }

            return false;
        }
    }

    class console_window::state
    {
    public:
        char filterBuf[256]{};
        u32 filterLen{0};
        ui::text_input_state filterInputState{};
        flags<log::severity, g_severityCount> disabledSeverities{};
        unordered_set<u32> selectedMessages{};
        bool copyRequested{};
        usize lastSelectedIdx{usize(-1)};
    };

    console_window::console_window() = default;

    console_window::~console_window()
    {
        if (m_frameGraph)
        {
            m_uiHost.shutdown(*m_frameGraph);
        }
    }

    void console_window::init(const window_update_context& ctx)
    {
        m_logQueue = ctx.services.find<const log_queue>();
        OBLO_ASSERT(m_logQueue);

        m_frameGraph = ctx.services.find<frame_graph>();
        if (m_frameGraph)
        {
            m_uiHost.init(*m_frameGraph);
            m_uiHost.ui().set_clipboard_callbacks({
                .get = [](void*) -> string_view
                {
                    const char* s = ImGui::GetClipboardText();
                    return s ? string_view{s} : string_view{};
                },
                .set =
                    [](void*, string_view text)
                {
                    string_builder sb;
                    sb.append(text);
                    ImGui::SetClipboardText(sb.c_str());
                },
            });
        }

        m_state = std::make_unique<state>();
    }

    bool console_window::update(const window_update_context&)
    {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2());

        bool open{true};

        if (ImGui::Begin("Console", &open, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse))
        {
            if (m_frameGraph && m_uiHost.begin_frame(ImGui::GetIO().DeltaTime))
            {
                ui::context& u = m_uiHost.ui();
                const auto& messages = m_logQueue->get_messages();

                {
                    auto root = ui::panel(u,
                        u.make_id("console_root"),
                        {
                            .backgroundColor = u.get_theme().windowBg,
                            .cornerRadius = 0.f,
                            .padding = {8.f, 8.f, 6.f, 6.f},
                            .direction = ui::layout_direction::top_to_bottom,
                            .gap = 6.f,
                            .width = ui::percent_size(1.f),
                            .height = ui::percent_size(1.f),
                        });

                    // Toolbar: filter input, Clear, severity toggles, Auto-scroll
                    {
                        auto bar = ui::panel(u,
                            u.make_id("toolbar"),
                            {
                                .backgroundColor = u.get_theme().panelBg,
                                .cornerRadius = 4.f,
                                .padding = {6.f, 6.f, 4.f, 4.f},
                                .direction = ui::layout_direction::left_to_right,
                                .gap = 6.f,
                                .width = ui::percent_size(1.f),
                                .height = ui::fit_size(),
                                .alignment = ui::alignment::center_left(),
                            });

                        const ui::layout_id filterId = u.make_id("filter");
                        const bool filterWasFocused = m_state->filterInputState.focused;
                        ui::text_input(u,
                            filterId,
                            m_state->filterBuf,
                            m_state->filterLen,
                            u32(array_size(m_state->filterBuf) - 1),
                            m_state->filterInputState,
                            "Filter logs..."_hsv,
                            {.padding = {8.f, 22.f, 4.f, 4.f}, .width = ui::fixed_size(220.f)});

                        if (filterWasFocused && u.key_pressed_this_frame(keyboard_key::escape) && m_state->filterLen > 0)
                        {
                            m_state->filterLen = 0;
                            m_state->filterBuf[0] = '\0';
                            m_state->filterInputState.cursor = 0;
                            m_state->filterInputState.selectAll = false;
                        }

                        if (m_state->filterLen > 0)
                        {
                            const ui::layout_id clearBtnId = u.make_id("clear_filter");
                            const bool hovClear = u.is_hovered(clearBtnId);
                            {
                                auto clr = ui::container_builder{}
                                               .id(clearBtnId)
                                               .width(ui::fixed_size(18.f))
                                               .height(ui::fixed_size(18.f))
                                               .background_color(hovClear ? u.get_theme().frameBgHovered : ui::color{0.f, 0.f, 0.f, 0.f})
                                               .corner_radius(3.f)
                                               .align(ui::alignment::center())
                                               .floating({
                                                   .anchorId = filterId,
                                                   .anchorPoint = {ui::alignment_x::right, ui::alignment_y::center},
                                                   .selfPoint = {ui::alignment_x::right, ui::alignment_y::center},
                                                   .offset = {-3.f, 0.f},
                                                   .zIndex = 10.f,
                                               })
                                               .build(u.get_layout());
                                ui::label(u, {}, "x"_hsv, {.textColor = hovClear ? u.get_theme().text : u.get_theme().textDisabled});
                            }

                            if (u.was_clicked(clearBtnId))
                            {
                                m_state->filterLen = 0;
                                m_state->filterBuf[0] = '\0';
                                m_state->filterInputState.cursor = 0;
                                m_state->filterInputState.selectAll = false;
                            }
                        }

                        if (ui::button(u, u.make_id("copy"), "Copy"_hsv))
                        {
                            m_state->copyRequested = true;
                        }

                        for (u32 s = 0; s < g_severityCount; ++s)
                        {
                            const auto sev = log::severity(s);
                            bool enabled = !m_state->disabledSeverities.contains(sev);
                            if (ui::checkbox(u, u.make_id(100u + s), enabled, g_severityNames[s]))
                            {
                                if (enabled)
                                {
                                    m_state->disabledSeverities.unset(sev);
                                }
                                else
                                {
                                    m_state->disabledSeverities.set(sev);
                                }
                            }
                        }

                        ui::checkbox(u, u.make_id("autoscroll"), m_autoScroll, "Auto-scroll"_hsv);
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
                            {.gap = 0.f, .width = ui::percent_size(1.f), .height = ui::percent_size(1.f)});

                        const ui::theme& th = u.get_theme();

                        const string_view filterView{m_state->filterBuf, m_state->filterLen};
                        const usize maxDisplay = 500;
                        const usize startIdx = messages.size() > maxDisplay ? (messages.size() - maxDisplay) : 0;

                        usize displayIdx = 0;

                        for (usize i = startIdx; i < messages.size(); ++i)
                        {
                            const auto& msg = messages[i];
                            if (m_state->disabledSeverities.contains(msg.severity))
                            {
                                continue;
                            }

                            if (!contains_case_insensitive(msg.content, filterView))
                            {
                                continue;
                            }

                            const u32 sevIdx = min(u32(msg.severity), g_severityCount - 1u);
                            const auto rowId = u.make_id(u32(i + 1000u));
                            const bool selected = m_state->selectedMessages.contains(u32(i));

                            ui::color rowBg{0.f, 0.f, 0.f, 0.f};

                            if (selected)
                            {
                                rowBg = {th.accent.r, th.accent.g, th.accent.b, 0.28f};
                            }
                            else if (displayIdx % 2 == 1)
                            {
                                rowBg = {1.f, 1.f, 1.f, 0.03f};
                            }

                            {
                                auto row = ui::container_builder{}
                                               .id(rowId)
                                               .direction(ui::layout_direction::left_to_right)
                                               .width(ui::percent_size(1.f))
                                               .height(ui::fit_size())
                                               .background_color(rowBg)
                                               .padding({4.f, 4.f, 3.f, 3.f})
                                               .gap(6.f)
                                               .align_y(ui::alignment_y::center)
                                               .build(u.get_layout());

                                ui::label(u,
                                    {},
                                    hashed_string_view{g_severityLabels[sevIdx]},
                                    {
                                        .textColor = g_severityColors[sevIdx],
                                        .padding = {0.f, 0.f, 0.f, 0.f},
                                        .width = ui::fixed_size(64.f),
                                    });

                                ui::label(u,
                                    {},
                                    hashed_string_view{msg.content},
                                    {
                                        .textColor = th.text,
                                        .padding = {0.f, 0.f, 0.f, 0.f},
                                    });
                            }

                            if (u.was_clicked(rowId))
                            {
#if defined(__APPLE__)
                                const bool primaryMod = u.key_down(keyboard_key::left_super) || u.key_down(keyboard_key::right_super);
#else
                                const bool primaryMod = u.key_down(keyboard_key::left_ctrl) || u.key_down(keyboard_key::right_ctrl);
#endif
                                const bool shiftMod = u.key_down(keyboard_key::left_shift) || u.key_down(keyboard_key::right_shift);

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

                            ++displayIdx;
                        }
                    }

                    if (m_state->copyRequested)
                    {
                        m_state->copyRequested = false;

                        const string_view filterView{m_state->filterBuf, m_state->filterLen};
                        const usize maxDisplay = 500;
                        const usize startIdx = messages.size() > maxDisplay ? (messages.size() - maxDisplay) : 0;

                        string_builder copy;

                        for (usize i = startIdx; i < messages.size(); ++i)
                        {
                            const auto& msg = messages[i];

                            if (!m_state->selectedMessages.empty() && !m_state->selectedMessages.contains(u32(i)))
                            {
                                continue;
                            }

                            if (m_state->selectedMessages.empty() &&
                                (m_state->disabledSeverities.contains(msg.severity) ||
                                    !contains_case_insensitive(msg.content, filterView)))
                            {
                                continue;
                            }

                            const u32 sevIdx = min(u32(msg.severity), g_severityCount - 1u);

                            if (copy.size() > 0)
                            {
                                copy.append("\n");
                            }

                            copy.append(g_severityLabels[sevIdx]).append(msg.content);
                        }

                        if (copy.size() > 0)
                        {
                            u.set_clipboard_text(copy.view());
                        }
                    }
                }

                m_uiHost.end_frame(*m_frameGraph);
            }
        }

        ImGui::End();

        ImGui::PopStyleVar(1);

        return open;
    }
}
