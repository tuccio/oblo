#pragma once

#include <oblo/core/type_id.hpp>
#include <oblo/math/vec3.hpp>
#include <oblo/nodes/common/fundamental_types.hpp>
#include <oblo/nodes/common/zero_properties_node.hpp>
#include <oblo/nodes/node_descriptor.hpp>
#include <oblo/nodes/node_graph.hpp>
#include <oblo/nodes/node_interface.hpp>
#include <oblo/nodes/node_property_descriptor.hpp>
#include <oblo/properties/property_value_wrapper.hpp>
#include <oblo/properties/serialization/data_document.hpp>

namespace oblo
{
    template <node_primitive_kind Kind, typename T, typename Base>
    class constant_node_base : public node_interface
    {
    public:
        static constexpr cstring_view category = "Constants";

    public:
        void on_create(const node_graph_context& g) override
        {
            const h32 out = g.add_out_pin({
                .id = "3168ae07-af54-4a01-a861-7c56d7d90418"_uuid,
                .name = "Value",
            });

            g.set_deduced_type(out, get_node_primitive_type_id<Kind>());
        }

        void on_input_change(const node_graph_context&) override
        {
            OBLO_ASSERT(false, "This should not happen, we have no inputs");
        }

        void fetch_properties_descriptors(dynamic_array<node_property_descriptor>& outDescriptors) const override
        {
            outDescriptors.push_back({
                .name = "value",
                .typeId = get_node_primitive_type_id<Kind>(),
            });
        }

        void store(data_document& doc, u32 nodeIndex) const override
        {
            doc.child_value(nodeIndex, "value"_hsv, property_value_wrapper{m_value});
        }

        void load(const data_document& doc, u32 nodeIndex) override
        {
            const auto childIndex = doc.find_child(nodeIndex, "value"_hsv);
            const auto r = Base::read_value(doc, childIndex);

            if (r)
            {
                m_value = *r;
            }
        }

    protected:
        T m_value{};
    };

    class bool_constant_node final : public constant_node_base<node_primitive_kind::boolean, bool, bool_constant_node>
    {
    public:
        static constexpr uuid id = "07a7955f-4aa9-4ae6-a781-9d8417755249"_uuid;
        static constexpr cstring_view name = "Boolean Constant";

        static auto read_value(const data_document& doc, u32 nodeIndex)
        {
            return doc.read_bool(nodeIndex);
        }

        bool generate(const node_graph_context&,
            abstract_syntax_tree& ast,
            h32<ast_node> parent,
            const span<const h32<ast_node>>,
            dynamic_array<h32<ast_node>>& outputs) const override
        {
            const h32 out = ast.add_node(parent, ast_u32_constant{.value = u32{m_value}});
            outputs.emplace_back(out);
            return true;
        }
    };

    class i32_constant_node final : public constant_node_base<node_primitive_kind::i32, i32, i32_constant_node>
    {
    public:
        static constexpr uuid id = "e6b96480-a66f-4b08-83e8-235722d79a7a"_uuid;
        static constexpr cstring_view name = "Integer Constant";

        static expected<i32> read_value(const data_document& doc, u32 nodeIndex)
        {
            const expected v = doc.read_f64(nodeIndex);

            if (!v)
            {
                return "Node graph operation failed"_err;
            }

            return i32(*v);
        }

        bool generate(const node_graph_context&,
            abstract_syntax_tree& ast,
            h32<ast_node> parent,
            const span<const h32<ast_node>>,
            dynamic_array<h32<ast_node>>& outputs) const override
        {
            const h32 out = ast.add_node(parent, ast_i32_constant{.value = m_value});
            outputs.emplace_back(out);
            return true;
        }
    };

    class f32_constant_node final : public constant_node_base<node_primitive_kind::f32, f32, f32_constant_node>
    {
    public:
        static constexpr uuid id = "53b6e2bf-f0fc-43e3-ade4-25f3a74a42e1"_uuid;
        static constexpr cstring_view name = "Float Constant";

        static auto read_value(const data_document& doc, u32 nodeIndex)
        {
            return doc.read_f32(nodeIndex);
        }

        bool generate(const node_graph_context&,
            abstract_syntax_tree& ast,
            h32<ast_node> parent,
            const span<const h32<ast_node>>,
            dynamic_array<h32<ast_node>>& outputs) const override
        {
            const h32 out = ast.add_node(parent, ast_f32_constant{.value = m_value});
            outputs.emplace_back(out);
            return true;
        }
    };

    class vec3_constant_node final : public node_interface
    {
    public:
        static constexpr uuid id = "a41d6255-b421-4301-b11d-57424bb5186f"_uuid;
        static constexpr cstring_view name = "Vec3 Constant";
        static constexpr cstring_view category = "Constants";

        void on_create(const node_graph_context& g) override
        {
            const h32 xyz = g.add_out_pin({
                .id = "3168ae07-af54-4a01-a861-7c56d7d90418"_uuid,
                .name = "xyz",
            });

            const h32 x = g.add_out_pin({
                .id = "f4df18de-a26d-4609-bc26-067637f81cea"_uuid,
                .name = "x",
            });

            const h32 y = g.add_out_pin({
                .id = "466a1a53-f330-41db-9498-6bef6a9878d3"_uuid,
                .name = "y",
            });

            const h32 z = g.add_out_pin({
                .id = "1c50285d-147d-4362-a9dd-54e63dfbcebd"_uuid,
                .name = "z",
            });

            g.set_deduced_type(xyz, get_node_primitive_type_id<node_primitive_kind::vec3>());
            g.set_deduced_type(x, get_node_primitive_type_id<node_primitive_kind::f32>());
            g.set_deduced_type(y, get_node_primitive_type_id<node_primitive_kind::f32>());
            g.set_deduced_type(z, get_node_primitive_type_id<node_primitive_kind::f32>());
        }

        void on_input_change(const node_graph_context&) override
        {
            OBLO_ASSERT(false, "This should not happen, we have no inputs");
        }

        void fetch_properties_descriptors(dynamic_array<node_property_descriptor>& outDescriptors) const override
        {
            // Only the vec3 is a real property, even though we have some derivative outputs
            outDescriptors.push_back({
                .name = "xyz",
                .typeId = get_node_primitive_type_id<node_primitive_kind::vec3>(),
            });
        }

        void store(data_document& doc, u32 nodeIndex) const override
        {
            const u32 xyz = doc.child_array(nodeIndex, "xyz"_hsv, 3);

            const auto range = doc.children(xyz);

            auto it = range.begin();

            for (u32 i = 0; i < 3 && it != range.end(); ++i, ++it)
            {
                doc.make_value(*it, property_value_wrapper{m_value[i]});
            }
        }

        void load(const data_document& doc, u32 nodeIndex) override
        {
            const auto xyz = doc.find_child(nodeIndex, "xyz"_hsv);

            if (doc.is_array(xyz) && doc.children_count(xyz) == 3)
            {
                const auto range = doc.children(xyz);

                auto it = range.begin();

                for (u32 i = 0; i < 3 && it != range.end(); ++i, ++it)
                {
                    m_value[i] = doc.read_f32(*it).value_or(0.f);
                }
            }
        }

        bool generate(const node_graph_context&,
            abstract_syntax_tree& ast,
            h32<ast_node> parent,
            const span<const h32<ast_node>>,
            dynamic_array<h32<ast_node>>& outputs) const override
        {
            const h32 xyz = ast.add_node(parent, ast_construct_type{.type = "vec3"_hsv});

            ast.add_node(ast.add_node(xyz, ast_function_argument{}), ast_f32_constant{.value = m_value.x});
            ast.add_node(ast.add_node(xyz, ast_function_argument{}), ast_f32_constant{.value = m_value.y});
            ast.add_node(ast.add_node(xyz, ast_function_argument{}), ast_f32_constant{.value = m_value.z});

            outputs.emplace_back(xyz);

            const h32 x = ast.add_node(parent, ast_f32_constant{.value = m_value.x});
            const h32 y = ast.add_node(parent, ast_f32_constant{.value = m_value.y});
            const h32 z = ast.add_node(parent, ast_f32_constant{.value = m_value.z});

            outputs.emplace_back(x);
            outputs.emplace_back(y);
            outputs.emplace_back(z);

            return true;
        }

    private:
        vec3 m_value{};
    };

    template <typename Derived>
    class named_f32_constant_node : public zero_properties_node
    {
    public:
        static constexpr cstring_view category = "Constants";

        void on_create(const node_graph_context& g) override
        {
            const h32 out = g.add_out_pin({
                .id = "311ff91e-ae03-4341-8818-0c316b17e9ef"_uuid,
                .name = "Value",
            });

            g.set_deduced_type(out, get_node_primitive_type_id<node_primitive_kind::f32>());
        }

        void on_input_change(const node_graph_context&) override {}

        bool generate(const node_graph_context&,
            abstract_syntax_tree& ast,
            h32<ast_node> parent,
            const span<const h32<ast_node>>,
            dynamic_array<h32<ast_node>>& outputs) const override
        {
            outputs.emplace_back(ast.add_node(parent, ast_f32_constant{.value = Derived::value}));
            return true;
        }
    };

    class pi_constant_node final : public named_f32_constant_node<pi_constant_node>
    {
    public:
        static constexpr uuid id = "49d49edf-60ae-4bca-bc41-9c3af9286ffd"_uuid;
        static constexpr cstring_view name = "Pi";
        static constexpr f32 value = 3.14159265358979323846f;
    };

    class two_pi_constant_node final : public named_f32_constant_node<two_pi_constant_node>
    {
    public:
        static constexpr uuid id = "d73f86ea-e87f-4ccb-b122-e2968e220e2d"_uuid;
        static constexpr cstring_view name = "Two Pi";
        static constexpr f32 value = 6.28318530717958647692f;
    };

    class half_pi_constant_node final : public named_f32_constant_node<half_pi_constant_node>
    {
    public:
        static constexpr uuid id = "f509486c-9b79-4d93-859b-a24ee9d196c9"_uuid;
        static constexpr cstring_view name = "Half Pi";
        static constexpr f32 value = 1.57079632679489661923f;
    };
}