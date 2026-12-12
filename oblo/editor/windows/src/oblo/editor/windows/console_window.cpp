#include <oblo/editor/windows/console_window.hpp>

#include <oblo/core/array_size.hpp>
#include <oblo/core/flags.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/core/utility.hpp>
#include <oblo/editor/service_context.hpp>
#include <oblo/editor/services/log_queue.hpp>
#include <oblo/editor/ui/constants.hpp>
#include <oblo/editor/window_update_context.hpp>
#include <oblo/renderer/graph/frame_graph.hpp>

#include <imgui.h>

#include <cctype>
#include <unordered_set>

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

        constexpr ::oblo::ui::color g_severityColors[g_severityCount]{
            colors::blue,   // Debug
            colors::green,  // Info
            colors::yellow, // Warn
            colors::red,    // Error
        };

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

            for (usize i = 0; i + needle.size() <= haystack.size(); ++i)
            {
                bool match = true;
                for (usize j = 0; j < needle.size(); ++j)
                {
                    if (std::tolower(u8(haystack[i + j])) != std::tolower(u8(needle[j])))
                    {
                        match = false;
                        break;
                    }
                }
                if (match)
                {
                    return true;
                }
            }

            return false;
        }
    }

    class console_window::state
    {
    public:
        char filterBuf[256]{};
        u32 filterLen{0};
        ::oblo::ui::text_input_state filterInputState{};
        flags<log::severity, g_severityCount> disabledSeverities{};
        std::unordered_set<u32> selectedMessages{};
        bool copyRequested{};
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

                        ui::text_input(u,
                            u.make_id("filter"),
                            m_state->filterBuf,
                            m_state->filterLen,
                            u32(array_size(m_state->filterBuf) - 1),
                            m_state->filterInputState,
                            "Filter logs..."_hsv,
                            {.width = ui::fixed_size(220.f)});

                        if (ui::button(u, u.make_id("clear_filter"), "Clear"_hsv))
                        {
                            m_state->filterLen = 0;
                            m_state->filterBuf[0] = '\0';
                            m_state->filterInputState.cursor = 0;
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
                        auto scroll = ui::scroll_area(u,
                            scrollId,
                            {.width = ui::percent_size(1.f), .height = ui::percent_size(1.f)});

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
                            const ui::text_span spans[] = {
                                {.text = g_severityLabels[sevIdx], .color = g_severityColors[sevIdx]},
                                {.text = msg.content, .color = th.text},
                            };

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

                            ui::rich_label(u,
                                rowId,
                                spans,
                                {
                                    .textColor = th.text,
                                    .backgroundColor = rowBg,
                                    .padding = {4.f, 4.f, 2.f, 2.f},
                                    .width = ui::percent_size(1.f),
                                });

                            if (u.was_clicked(rowId))
                            {
                                if (u.key_down(keyboard_key::left_ctrl))
                                {
                                    if (m_state->selectedMessages.contains(u32(i)))
                                    {
                                        m_state->selectedMessages.erase(u32(i));
                                    }
                                    else
                                    {
                                        m_state->selectedMessages.insert(u32(i));
                                    }
                                }
                                else
                                {
                                    m_state->selectedMessages.clear();
                                    m_state->selectedMessages.insert(u32(i));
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
