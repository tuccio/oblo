#pragma once

#include <oblo/core/types.hpp>
#include <oblo/math/vec2.hpp>
#include <oblo/ui/ui.hpp>

namespace oblo
{
    struct game_ui_overlay
    {
        ui::context ctx;
        // Logical viewport size in UI coordinates (written by the host).
        vec2 viewportSize{1280.f, 720.f};
        // When true, the host shows/unclips the OS cursor while keeping editor input gated.
        bool wantsCursor{};
    };
}
