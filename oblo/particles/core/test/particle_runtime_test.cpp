#include <oblo/core/filesystem/filesystem.hpp>
#include <oblo/particles/particle_emitter_runtime.hpp>
#include <oblo/particles/particle_resources.hpp>

#include <gtest/gtest.h>

namespace oblo
{
    TEST(particle_resource, compiled_particle_system_round_trip)
    {
        compiled_particle_system original;
        original.desc = {
            .capacity = 2048,
            .blendMode = particle_blend_mode::alpha,
            .softFadeDistance = 0.35f,
            .emitLightIntoFog = true,
            .textureAsset = "5022c4ba-64e4-4181-a79e-ae86d5cc8007"_uuid,
        };
        original.vulkanSpirv = {
            .spawn = {"3f977a1e-834e-45b7-abbf-495122565ee5"_uuid},
            .update = {"d0e083b0-b51e-4449-89d6-a7a46edad3e5"_uuid},
            .renderVert = {"5022c4ba-64e4-4181-a79e-ae86d5cc8007"_uuid},
            .renderFrag = {"cf278272-f55d-4adf-aa62-6f004c3518cc"_uuid},
        };

        const cstring_view tempPath = "test_compiled_particle_system.json";
        ASSERT_TRUE(save(original, tempPath));

        compiled_particle_system loaded;
        const auto loadRes = load(loaded, tempPath);
        filesystem::remove(tempPath).assert_value();
        ASSERT_TRUE(loadRes) << loadRes.error().message;

        EXPECT_EQ(loaded.desc.capacity, original.desc.capacity);
        EXPECT_EQ(loaded.desc.blendMode, original.desc.blendMode);
        EXPECT_FLOAT_EQ(loaded.desc.softFadeDistance, original.desc.softFadeDistance);
        EXPECT_EQ(loaded.desc.emitLightIntoFog, original.desc.emitLightIntoFog);
        EXPECT_EQ(loaded.desc.textureAsset, original.desc.textureAsset);
        EXPECT_EQ(loaded.vulkanSpirv.spawn.id, original.vulkanSpirv.spawn.id);
        EXPECT_EQ(loaded.vulkanSpirv.update.id, original.vulkanSpirv.update.id);
        EXPECT_EQ(loaded.vulkanSpirv.renderVert.id, original.vulkanSpirv.renderVert.id);
        EXPECT_EQ(loaded.vulkanSpirv.renderFrag.id, original.vulkanSpirv.renderFrag.id);
    }

    TEST(particle_emitter_runtime, rate_accumulation_and_bursts)
    {
        particle_emitter_settings emitter;
        emitter.playing = true;
        emitter.looping = true;
        emitter.duration = 1.0f;
        emitter.spawnRate = 10.0f;
        emitter.bursts.push_back({.timeOffset = 0.25f, .count = 20});

        particle_emitter_runtime rt;

        // 0.05s at 10/s -> 0.5 accumulated -> 0 spawned
        EXPECT_EQ(rt.step(emitter, 100, 0.05f).spawnCount, 0u);
        // 0.05s more -> 1.0 accumulated -> 1 spawned
        EXPECT_EQ(rt.step(emitter, 100, 0.05f).spawnCount, 1u);
        // Advance across burst at 0.25s -> 2 rate + 20 burst = 22
        EXPECT_EQ(rt.step(emitter, 100, 0.20f).spawnCount, 22u);

        // One-shot manual burst clamped to capacity
        rt.trigger_burst(500);
        EXPECT_EQ(rt.step(emitter, 100, 0.01f).spawnCount, 100u);

        // Paused emitter produces nothing
        emitter.playing = false;
        EXPECT_EQ(rt.step(emitter, 100, 0.5f).spawnCount, 0u);
    }
}
