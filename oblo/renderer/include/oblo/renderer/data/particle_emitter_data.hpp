#pragma once

#include <oblo/core/span.hpp>
#include <oblo/core/types.hpp>
#include <oblo/math/vec3.hpp>
#include <oblo/math/vec4.hpp>

namespace oblo
{
    struct particle_emitter_data
    {
        u32 entityId{0};
        vec3 position{};
        f32 deltaTime{0.f};
        f32 totalTime{0.f};
        u32 capacity{0};
        u32 spawnCount{0};
        u32 shape{0};
        u32 alignment{0};
        f32 stretchFactor{0.25f};
        f32 softFadeDistance{0.25f};
        bool additive{false};
        bool emitLightIntoFog{false};
        span<const byte> spawnSpirv{};
        span<const byte> updateSpirv{};
        span<const byte> renderVertSpirv{};
        span<const byte> renderFragSpirv{};
        span<const vec4> variables{};
    };
}
