#pragma once

#include <oblo/core/buffered_array.hpp>
#include <oblo/core/handle.hpp>
#include <oblo/core/string/string.hpp>
#include <oblo/core/types.hpp>
#include <oblo/core/uuid.hpp>

namespace oblo
{
    enum class particle_blend_mode : u8
    {
        alpha,
        additive,
    };

    // Needs to match the slang equivalent
    enum class particle_shape : u8
    {
        soft_circle,
        circle,
        rectangle,
    };

    // Needs to match the slang equivalent
    enum class particle_alignment : u8
    {
        camera_billboard,
        velocity_stretched,
    };

    struct particle_system_desc
    {
        u32 capacity{4096};
        particle_blend_mode blendMode{particle_blend_mode::alpha};
        particle_shape shape{particle_shape::soft_circle};
        particle_alignment alignment{particle_alignment::camera_billboard};
        f32 stretchFactor{0.25f};
        f32 softFadeDistance{0.25f};
        bool emitLightIntoFog{false};
        uuid textureAsset{};
    };

    struct particle_burst
    {
        f32 timeOffset{0.f};
        u32 count{0};
    };

    struct particle_emitter_settings
    {
        bool playing{true};
        bool looping{true};
        f32 duration{5.f};
        f32 spawnRate{50.f};
        buffered_array<particle_burst, 4> bursts;
        bool localSpace{false};
    };

    struct compiled_particle_module
    {
        string slangSource;
        u64 contentHash{0};
        bool hasSpawnEvent{false};
        bool hasUpdateEvent{false};
    };
}
