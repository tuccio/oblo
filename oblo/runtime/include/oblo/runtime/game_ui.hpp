#pragma once

#include <oblo/core/types.hpp>
#include <oblo/math/vec2.hpp>
#include <oblo/ui/ui.hpp>

namespace oblo
{
    struct game_ui_overlay
    {
        ui::context ctx;
        // When true, the host shows/unclips the OS cursor while keeping editor input gated.
        bool wantsCursor{};
    };
}
