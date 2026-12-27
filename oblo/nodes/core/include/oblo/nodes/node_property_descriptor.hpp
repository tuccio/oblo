#pragma once

#include <oblo/core/string/string.hpp>
#include <oblo/core/types.hpp>
#include <oblo/core/uuid.hpp>

namespace oblo
{
    enum class node_property_hint : u8
    {
        none,
        color,
    };

    struct node_property_descriptor
    {
        string name;
        uuid typeId{};
        node_property_hint hint{node_property_hint::none};
    };
}