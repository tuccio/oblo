#include <oblo/editor/windows/console_window.hpp>

#include <oblo/core/array_size.hpp>
#include <oblo/core/flags.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/core/utility.hpp>
#include <oblo/editor/service_context.hpp>
#include <oblo/editor/services/log_queue.hpp>
#include <oblo/editor/window_update_context.hpp>
#include <oblo/renderer/renderer.hpp>

#include <imgui.h>

#include <cctype>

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
            {0.40f, 0.72f, 0.98f, 1.f}, // Debug
            {0.42f, 0.88f, 0.56f, 1.f}, // Info
            {0.98f, 0.78f, 0.30f, 1.f}, // Warn
            {0.96f, 0.36f, 0.36f, 1.f}, // Error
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
    };

    console_window::console_window() = default;

    console_window::~console_window()
    {
        if (m_renderer)
        {
            m_uiHost.shutdown(m_renderer->get_frame_graph());
        }
    }

    void console_window::init(const window_update_context& ctx)
    {
        m_logQueue = ctx.services.find<const log_queue>();
        OBLO_ASSERT(m_logQueue);

        m_renderer = ctx.services.find<renderer>();
        if (m_renderer)
        {
            m_uiHost.init(m_renderer->get_frame_graph());
            m_uiHost.ui().set_clipboard_callbacks({
                .get = [](void*) -> string_view
                {
                    const char* s = ImGui::GetClipboardText();
                    return s ? string_view{s} : string_view{};
                },
                .set = [](void*, string_view text)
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
            if (m_renderer && m_uiHost.begin_frame(ImGui::GetIO().DeltaTime))
            {
                namespace ui = ::oblo::ui;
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
                    auto scroll = ui::scroll_area(u, scrollId, {.width = ui::percent_size(1.f), .height = ui::percent_size(1.f)});

                    const string_view filterView{m_state->filterBuf, m_state->filterLen};
                    const usize maxDisplay = 500;
                    const usize startIdx = messages.size() > maxDisplay ? (messages.size() - maxDisplay) : 0;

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
                            {.text = msg.content, .color = u.get_theme().text},
                        };

                        ui::rich_label(u, u.make_id(u32(i + 1000u)), spans, {.padding = {2.f, 2.f, 1.f, 1.f}});
                    }
                }
                }

                m_uiHost.end_frame(m_renderer->get_frame_graph());
            }
        }

        ImGui::End();

        ImGui::PopStyleVar(1);

        return open;
    }
}
