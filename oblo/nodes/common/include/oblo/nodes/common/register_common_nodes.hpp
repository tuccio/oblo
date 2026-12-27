#pragma once

#include <oblo/core/allocation_helpers.hpp>
#include <oblo/nodes/common/binary_operators.hpp>
#include <oblo/nodes/common/constant_nodes.hpp>
#include <oblo/nodes/common/fundamental_types.hpp>
#include <oblo/nodes/common/math_nodes.hpp>
#include <oblo/nodes/common/vec_nodes.hpp>
#include <oblo/nodes/node_descriptor.hpp>
#include <oblo/nodes/node_graph_registry.hpp>

namespace oblo
{
    namespace detail
    {
        inline void register_common_primitive(node_graph_registry& registry, node_primitive_type desc)
        {
            if (!registry.find_primitive_type(desc.id))
            {
                registry.register_primitive_type(std::move(desc)).assert_value("Failed to register common primitive");
            }
        }

        template <typename Node>
        void register_common_node(node_graph_registry& registry)
        {
            if (!registry.find_node(Node::id))
            {
                registry
                    .register_node({
                        .id = Node::id,
                        .name = string{Node::name},
                        .category = string{Node::category},
                        .instantiate = [](const any&) -> unique_ptr<node_interface> { return allocate_unique<Node>(); },
                    })
                    .assert_value("Failed to register common node");
            }
        }
    }

    inline void register_common_nodes(node_graph_registry& registry)
    {
        // Primitive types
        detail::register_common_primitive(registry, make_node_primitive_type<node_primitive_kind::execution>());
        detail::register_common_primitive(registry, make_node_primitive_type<node_primitive_kind::boolean>());
        detail::register_common_primitive(registry, make_node_primitive_type<node_primitive_kind::i32>());
        detail::register_common_primitive(registry, make_node_primitive_type<node_primitive_kind::u32>());
        detail::register_common_primitive(registry, make_node_primitive_type<node_primitive_kind::f32>());
        detail::register_common_primitive(registry, make_node_primitive_type<node_primitive_kind::vec2>());
        detail::register_common_primitive(registry, make_node_primitive_type<node_primitive_kind::vec3>());
        detail::register_common_primitive(registry, make_node_primitive_type<node_primitive_kind::vec4>());

        // Constant nodes
        detail::register_common_node<bool_constant_node>(registry);
        detail::register_common_node<i32_constant_node>(registry);
        detail::register_common_node<f32_constant_node>(registry);
        detail::register_common_node<vec3_constant_node>(registry);
        detail::register_common_node<pi_constant_node>(registry);
        detail::register_common_node<two_pi_constant_node>(registry);
        detail::register_common_node<half_pi_constant_node>(registry);

        // Math binary operators
        detail::register_common_node<add_operator>(registry);
        detail::register_common_node<sub_operator>(registry);
        detail::register_common_node<mul_operator>(registry);
        detail::register_common_node<div_operator>(registry);

        // Vector helpers
        detail::register_common_node<vec_nodes::make_vec3_node>(registry);

        // Math intrinsics
        detail::register_common_node<math_nodes::sine_node>(registry);
        detail::register_common_node<math_nodes::cosine_node>(registry);
        detail::register_common_node<math_nodes::tangent_node>(registry);
        detail::register_common_node<math_nodes::arctangent_node>(registry);
    }
}
