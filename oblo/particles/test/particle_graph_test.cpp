#include <oblo/ast/abstract_syntax_tree.hpp>
#include <oblo/core/dynamic_array.hpp>
#include <oblo/nodes/common/constant_nodes.hpp>
#include <oblo/nodes/node_graph.hpp>
#include <oblo/nodes/node_graph_registry.hpp>
#include <oblo/particles/particle_graph_compiler.hpp>
#include <oblo/particles/particle_nodes.hpp>
#include <oblo/properties/property_value_wrapper.hpp>
#include <oblo/properties/serialization/data_document.hpp>

#include <gtest/gtest.h>

namespace oblo
{
    TEST(particle_graph, compiles_spawn_and_update_with_kill_and_emissive)
    {
        node_graph_registry registry;
        particle_nodes::register_particle_nodes(registry);

        node_graph g;
        g.init(registry);

        const h32 onSpawn = g.add_node(particle_nodes::on_spawn_id);
        const h32 initParticle = g.add_node(particle_nodes::init_particle_id);
        const h32 posConst = g.add_node(vec3_constant_node::id);
        const h32 lifeConst = g.add_node(f32_constant_node::id);
        const h32 emissiveConst = g.add_node(f32_constant_node::id);

        const h32 onUpdate = g.add_node(particle_nodes::on_update_id);
        const h32 addGravity = g.add_node(particle_nodes::add_gravity_id);
        const h32 applyDrag = g.add_node(particle_nodes::apply_drag_id);
        const h32 integrate = g.add_node(particle_nodes::integrate_velocity_id);
        const h32 killIf = g.add_node(particle_nodes::kill_if_id);
        const h32 getAge = g.add_node(particle_nodes::get_age_id);
        const h32 gt = g.add_node(particle_nodes::greater_than_f32_id);
        const h32 maxAgeConst = g.add_node(f32_constant_node::id);

        ASSERT_TRUE(onSpawn && initParticle && posConst && lifeConst && emissiveConst);
        ASSERT_TRUE(onUpdate && addGravity && applyDrag && integrate && killIf && getAge && gt && maxAgeConst);

        const auto setF32 = [&g](h32<node_graph_node> node, f32 v)
        {
            data_document doc;
            doc.init();
            doc.child_value(doc.get_root(), "value"_hsv, property_value_wrapper{v});
            g.load(node, doc, doc.get_root());
        };

        setF32(lifeConst, 2.5f);
        setF32(emissiveConst, 4.0f);
        setF32(maxAgeConst, 2.0f);

        const auto outPin = [&g](h32<node_graph_node> n, usize idx)
        {
            dynamic_array<h32<node_graph_out_pin>> pins;
            g.fetch_out_pins(n, pins);
            return pins[idx];
        };

        const auto inPin = [&g](h32<node_graph_node> n, usize idx)
        {
            dynamic_array<h32<node_graph_in_pin>> pins;
            g.fetch_in_pins(n, pins);
            return pins[idx];
        };

        // Spawn graph
        ASSERT_TRUE(g.connect(outPin(onSpawn, 0), inPin(initParticle, 0)));
        ASSERT_TRUE(g.connect(outPin(posConst, 0), inPin(initParticle, 1)));      // Position
        ASSERT_TRUE(g.connect(outPin(lifeConst, 0), inPin(initParticle, 3)));     // Lifetime
        ASSERT_TRUE(g.connect(outPin(emissiveConst, 0), inPin(initParticle, 7))); // Emissive

        // Update graph
        ASSERT_TRUE(g.connect(outPin(onUpdate, 0), inPin(addGravity, 0)));
        ASSERT_TRUE(g.connect(outPin(addGravity, 0), inPin(applyDrag, 0)));
        ASSERT_TRUE(g.connect(outPin(applyDrag, 0), inPin(integrate, 0)));
        ASSERT_TRUE(g.connect(outPin(integrate, 0), inPin(killIf, 0)));
        ASSERT_TRUE(g.connect(outPin(getAge, 0), inPin(gt, 0)));
        ASSERT_TRUE(g.connect(outPin(maxAgeConst, 0), inPin(gt, 1)));
        ASSERT_TRUE(g.connect(outPin(gt, 0), inPin(killIf, 1)));

        const particle_graph_compiler compiler;
        const auto compiled = compiler.compile(g);
        ASSERT_TRUE(compiled) << compiled.error().message;

        EXPECT_TRUE(compiled->hasSpawnEvent);
        EXPECT_TRUE(compiled->hasUpdateEvent);
        EXPECT_NE(compiled->contentHash, 0u);

        const string_view src = compiled->slangSource.as<string_view>();
        EXPECT_NE(src.find("import particles.particle_common;"), string_view::npos);
        EXPECT_NE(src.find("void particle_init(inout particle p, inout uint rng, particle_frame_params params)"),
            string_view::npos);
        EXPECT_NE(src.find("void particle_update(inout particle p, inout uint rng, inout bool alive, "
                           "particle_frame_params params)"),
            string_view::npos);
        EXPECT_NE(src.find("p.position ="), string_view::npos);
        EXPECT_NE(src.find("p.lifetime = 2.5f;"), string_view::npos);
        EXPECT_NE(src.find("p.emissive = 4.0f;"), string_view::npos);
        EXPECT_NE(src.find("p.velocity ="), string_view::npos);
        EXPECT_NE(src.find("if ((p.age > 2.0f))"), string_view::npos);
        EXPECT_NE(src.find("alive = false;"), string_view::npos);
    }

    TEST(particle_graph, empty_graph_emits_stub_events)
    {
        node_graph_registry registry;
        particle_nodes::register_particle_nodes(registry);

        node_graph g;
        g.init(registry);

        const particle_graph_compiler compiler;
        const auto compiled = compiler.compile(g);
        ASSERT_TRUE(compiled) << compiled.error().message;

        EXPECT_FALSE(compiled->hasSpawnEvent);
        EXPECT_FALSE(compiled->hasUpdateEvent);
        EXPECT_NE(compiled->slangSource.as<string_view>().find("void particle_init("), string_view::npos);
        EXPECT_NE(compiled->slangSource.as<string_view>().find("void particle_update("), string_view::npos);
    }
}
