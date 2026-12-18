#pragma once

#include <oblo/core/types.hpp>

namespace oblo
{
    enum class texture_compression_target : u8
    {
        none,
        bcn,
    };

    struct artifact_target
    {
        texture_compression_target textureCompression = texture_compression_target::bcn;
    };
}
