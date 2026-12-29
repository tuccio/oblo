#pragma once

#include <oblo/core/string/hashed_string_view.hpp>
#include <oblo/editor/ui/editor_theme.hpp>
#include <oblo/ui/ui.hpp>

namespace oblo::editor
{
    inline bool overlay_icon_button(ui::context& u, ui::layout_id id, hashed_string_view icon, bool active)
    {
        const ui::theme& t = u.get_theme();
        const bool hov = u.is_hovered(id);
        {
            auto box = ui::container_builder{}
                           .id(id)
                           .width(ui::fixed_size(g_editorTheme.iconButtonSize))
                           .height(ui::fixed_size(g_editorTheme.iconButtonSize))
                           .background_color((hov || active) ? t.frameBgHovered : g_editorTheme.overlayBg)
                           .border_color(active ? t.accent : t.border)
                           .border_width(1.f)
                           .corner_radius(t.cornerRadius)
                           .align(ui::alignment::center())
                           .build(u.get_layout());

            ui::label(u,
                {},
                icon,
                {
                    .textColor = (hov || active) ? t.text : t.textDisabled,
                    .padding = {},
                });
        }
        return u.was_clicked(id);
    }
}
