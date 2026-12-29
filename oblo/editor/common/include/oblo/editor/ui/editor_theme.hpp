#pragma once

#include <oblo/core/types.hpp>
#include <oblo/ui/layout.hpp>

namespace oblo::editor
{
    struct editor_theme
    {
        ui::color axisX{0.85f, 0.25f, 0.25f, 1.f};
        ui::color axisY{0.25f, 0.78f, 0.35f, 1.f};
        ui::color axisZ{0.25f, 0.50f, 0.90f, 1.f};
        ui::color axisW{0.85f, 0.65f, 0.20f, 1.f};

        ui::color danger{0.78f, 0.17f, 0.17f, 1.f};
        ui::color play{0.25f, 0.80f, 0.35f, 1.f};
        ui::color stop{0.85f, 0.25f, 0.25f, 1.f};

        ui::color badgeBg{0.f, 0.f, 0.f, 0.35f};
        ui::color overlayBg{0.11f, 0.12f, 0.15f, 0.88f};
        ui::color overlayBgStrong{0.11f, 0.12f, 0.15f, 0.92f};
        ui::color statusSuccess{0.25f, 0.78f, 0.45f, 0.95f};
        ui::color statusWarning{0.92f, 0.65f, 0.22f, 0.95f};
        f32 subtleTintAlpha{0.14f};
        f32 smallCornerRadius{3.f};
        f32 iconButtonSize{24.f};

        f32 cardWidth{116.f};
        f32 cardHeight{92.f};
        f32 cardGap{8.f};
    };

    inline constexpr editor_theme g_editorTheme{};
}
