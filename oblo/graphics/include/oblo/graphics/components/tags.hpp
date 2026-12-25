#pragma once

#include <oblo/reflection/codegen/annotations.hpp>

namespace oblo
{
    // Entities marked with this tag are skipped by the picking render pass, so they can never be picked.
    struct picking_excluded_tag
    {
    } OBLO_TAG("6aa868a4-f30a-4e8f-83bb-440cea981450", Transient);

    // Entities marked with this tag use alpha-masked materials (alphaCutoff > 0 with an albedo texture).
    struct alpha_masked_tag
    {
    } OBLO_TAG("8b7c4e2d-3f1a-4c9b-a5d2-7e6f0c1b2a3d", Transient);
}
