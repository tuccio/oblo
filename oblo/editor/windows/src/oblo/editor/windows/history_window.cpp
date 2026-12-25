#include <oblo/editor/windows/history_window.hpp>

#include <oblo/core/string/string_builder.hpp>
#include <oblo/editor/service_context.hpp>
#include <oblo/editor/services/undo_stack.hpp>
#include <oblo/editor/ui/ui_shell.hpp>
#include <oblo/editor/window_update_context.hpp>
#include <oblo/ui/ui.hpp>

namespace oblo::editor
{
    history_window::~history_window()
    {
        if (m_shell)
        {
            m_shell->remove_panel("history"_hsv);
        }
    }

    bool history_window::init(const window_update_context& ctx)
    {
        m_undoStack = ctx.services.find<undo_stack>();
        m_shell = ctx.services.find<ui_shell>();
        return m_undoStack != nullptr;
    }

    bool history_window::update(const window_update_context& ctx)
    {
        bool open{true};
        auto* const shell = ctx.services.find<ui_shell>();
        if (!shell || !m_undoStack)
        {
            return open;
        }

        if (shell->begin_panel("history"_hsv, "History", &open, ui::dock_zone::right))
        {
            ui::context& u = shell->ui();
            const ui::theme& t = u.get_theme();

            auto root = ui::panel(u,
                u.make_id("history_root"),
                {
                    .backgroundColor = t.panelBg,
                    .cornerRadius = 0.f,
                    .padding = {8.f, 8.f, 8.f, 8.f},
                    .direction = ui::layout_direction::top_to_bottom,
                    .gap = 6.f,
                    .width = ui::percent_size(1.f),
                    .height = ui::percent_size(1.f),
                });

            if (ui::button(u, u.make_id("history_clear"), "Clear History"_hsv, {.width = ui::percent_size(1.f)}))
            {
                m_undoStack->clear();
            }

            auto scroll = ui::scroll_area(u,
                u.make_id("history_scroll"),
                {.gap = 2.f, .width = ui::percent_size(1.f), .height = ui::fill_size()});

            const usize count = m_undoStack->size();
            const usize cursor = m_undoStack->current_index();

            if (ui::selectable(u, u.make_id(0u), "<Initial State>"_hsv, cursor == 0))
            {
                while (m_undoStack->current_index() > 0)
                {
                    m_undoStack->undo();
                }
            }

            string_builder sb;
            for (usize i = 0; i < count; ++i)
            {
                const auto& cmd = m_undoStack->command_at(i);
                const bool isCurrent = (i + 1 == cursor);
                const bool isUndone = (i >= cursor);

                sb.clear().append(cmd.description());
                if (isUndone)
                {
                    sb.append(" (undone)");
                }

                if (ui::selectable(u, u.make_id(u32(i + 1)), sb.as<hashed_string_view>(), isCurrent))
                {
                    const usize target = i + 1;
                    while (m_undoStack->current_index() > target)
                    {
                        m_undoStack->undo();
                    }
                    while (m_undoStack->current_index() < target)
                    {
                        m_undoStack->redo();
                    }
                }
            }

            shell->end_panel();
        }

        if (!open)
        {
            shell->remove_panel("history"_hsv);
        }

        return open;
    }
}
