#include <oblo/core/dynamic_array.hpp>
#include <oblo/core/filesystem/filesystem.hpp>
#include <oblo/nodes/node_graph_registry.hpp>
#include <oblo/particles/particle_asset.hpp>
#include <oblo/particles/particle_graph_compiler.hpp>
#include <oblo/particles/particle_nodes.hpp>

#include <gtest/gtest.h>

namespace oblo
{
    TEST(particle_asset, save_load_round_trip)
    {
        node_graph_registry registry;
        particle_nodes::register_particle_nodes(registry);

        particle_graph original;
        original.desc = {
            .capacity = 8192,
            .blendMode = particle_blend_mode::additive,
            .softFadeDistance = 0.75f,
            .emitLightIntoFog = true,
            .textureAsset = "d0e083b0-b51e-4449-89d6-a7a46edad3e5"_uuid,
        };
        original.graph.init(registry);

        const h32 onSpawn = original.graph.add_node(particle_nodes::on_spawn_id);
        const h32 initParticle = original.graph.add_node(particle_nodes::init_particle_id);
        ASSERT_TRUE(onSpawn && initParticle);

        dynamic_array<h32<node_graph_out_pin>> outPins;
        dynamic_array<h32<node_graph_in_pin>> inPins;
        original.graph.fetch_out_pins(onSpawn, outPins);
        original.graph.fetch_in_pins(initParticle, inPins);
        ASSERT_TRUE(original.graph.connect(outPins[0], inPins[0]));

        const cstring_view tempPath = "test_particle_graph_roundtrip.opgraph";
        ASSERT_TRUE(save(original, tempPath));

        particle_graph loaded;
        const auto loadRes = load(loaded, registry, tempPath);
        filesystem::remove(tempPath).assert_value();
        ASSERT_TRUE(loadRes) << loadRes.error().message;

        EXPECT_EQ(loaded.desc.capacity, original.desc.capacity);
        EXPECT_EQ(loaded.desc.blendMode, original.desc.blendMode);
        EXPECT_FLOAT_EQ(loaded.desc.softFadeDistance, original.desc.softFadeDistance);
        EXPECT_EQ(loaded.desc.emitLightIntoFog, original.desc.emitLightIntoFog);
        EXPECT_EQ(loaded.desc.textureAsset, original.desc.textureAsset);

        const particle_graph_compiler compiler;
        const auto origCompiled = compiler.compile(original.graph);
        const auto loadedCompiled = compiler.compile(loaded.graph);
        ASSERT_TRUE(origCompiled && loadedCompiled);
        EXPECT_TRUE(loadedCompiled->hasSpawnEvent);
        EXPECT_FALSE(loadedCompiled->hasUpdateEvent);
        EXPECT_EQ(origCompiled->slangSource, loadedCompiled->slangSource);
    }
}
