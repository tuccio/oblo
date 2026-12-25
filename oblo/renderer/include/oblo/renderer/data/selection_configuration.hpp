#pragma once

#include <oblo/core/types.hpp>

namespace oblo
{
    // Maximum number of entities highlighted by the viewport selection outline pass.
    constexpr u32 MaxSelectedOutlineEntities = 256;

    struct selection_configuration
    {
        u32 selectedEntityCount{};
        u32 selectedEntityIds[MaxSelectedOutlineEntities]{};
    };
}
