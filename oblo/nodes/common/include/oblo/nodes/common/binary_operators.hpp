#pragma once

#include <oblo/core/string/cstring_view.hpp>
#include <oblo/core/uuid.hpp>
#include <oblo/nodes/common/ast_utils.hpp>
#include <oblo/nodes/common/fundamental_types.hpp>
#include <oblo/nodes/common/zero_properties_node.hpp>
#include <oblo/nodes/node_descriptor.hpp>
#include <oblo/nodes/node_graph.hpp>
#include <oblo/nodes/node_interface.hpp>

namespace oblo
{
    // Binary operators that operate on types, they may need to promote if the types are not matching, so that all
    // operands and result type will be the same
    namespace uniform_binary_operator
    {
        inline void on_input_change(const node_graph_context& g,
            h32<node_graph_in_pin> lhs,
            h32<node_graph_in_pin> rhs,
            h32<node_graph_out_pin> out,
            uuid defaultIfMissing)
        {
            const uuid lhsInType = g.get_incoming_type(lhs);
            const uuid rhsInType = g.get_incoming_type(rhs);

            const uuid outType = g.find_promotion_rule(lhsInType.is_nil() ? defaultIfMissing : lhsInType,
                rhsInType.is_nil() ? defaultIfMissing : rhsInType);

            g.set_deduced_type(lhs, outType);
            g.set_deduced_type(rhs, outType);
            g.set_deduced_type(out, outType);
        }

        template <typename F>
        bool generate(const node_graph_context& g,
            abstract_syntax_tree& ast,
            h32<ast_node> parent,
            const span<const h32<ast_node>> inputs,
            dynamic_array<h32<ast_node>>& outputs,
            h32<node_graph_in_pin> lhs,
            h32<node_graph_in_pin> rhs,
            h32<node_graph_out_pin> out,
            F&& selectOp)
        {
            if (inputs.size() != 2)
            {
                return false;
            }

            const auto lhsType = g.get_incoming_type(lhs);
            const auto rhsType = g.get_incoming_type(rhs);

            const auto outType = g.get_deduced_type(out);

            h32<ast_node> lhsExpr = inputs[0];
            h32<ast_node> rhsExpr = inputs[1];

            if (lhsType != outType)
            {
                lhsExpr = ast_utils::make_type_conversion(ast, lhsExpr, lhsType, outType);
            }

            if (rhsType != outType)
            {
                rhsExpr = ast_utils::make_type_conversion(ast, rhsExpr, rhsType, outType);
            }

            if (!lhsExpr || !rhsExpr)
            {
                return false;
            }

            const expected<ast_binary_operator_kind> kind = selectOp(outType);

            if (!kind)
            {
                return false;
            }

            const h32 outExpr = ast.add_node(parent,
                ast_binary_operator{
                    .op = *kind,
                });

            ast.reparent(lhsExpr, outExpr);
            ast.reparent(rhsExpr, outExpr);

            outputs.emplace_back(outExpr);

            return true;
        }
    }

    template <typename Base>
    class binary_operator_base : public zero_properties_node
    {
    public:
        static constexpr cstring_view category = "Math";

    public:
        void on_create(const node_graph_context& g) override
        {
            m_lhs = g.add_in_pin({
                .id = "fcd0651c-6bf6-4933-84a3-d6ca05a60ae6"_uuid,
                .name = "A",
            });

            m_rhs = g.add_in_pin({
                .id = "fe917388-c132-420b-84df-bf1108a8992c"_uuid,
                .name = "B",
            });

            m_out = g.add_out_pin({
                .id = "4fe1662d-42c3-46d8-8351-57b23e33cb3c"_uuid,
                .name = "Result",
            });
        }

        void on_input_change(const node_graph_context& g) override
        {
            return static_cast<Base*>(this)->on_input_change_impl(g);
        }

        bool generate(const node_graph_context& g,
            abstract_syntax_tree& ast,
            h32<ast_node> parent,
            const span<const h32<ast_node>> inputs,
            dynamic_array<h32<ast_node>>& outputs) const override
        {
            return static_cast<const Base*>(this)->generate(g, ast, parent, inputs, outputs);
        }

    protected:
        h32<node_graph_in_pin> m_lhs{};
        h32<node_graph_in_pin> m_rhs{};
        h32<node_graph_out_pin> m_out{};
    };

    class add_operator final : public binary_operator_base<add_operator>
    {
    public:
        static constexpr uuid id = "13514366-b0af-4a25-a4c6-384bd7277a35"_uuid;
        static constexpr cstring_view name = "Add";

        void on_input_change_impl(const node_graph_context& g) const
        {
            constexpr uuid defaultType = get_node_primitive_type_id<node_primitive_kind::f32>();

            uniform_binary_operator::on_input_change(g, m_lhs, m_rhs, m_out, defaultType);
        }

        bool generate(const node_graph_context& g,
            abstract_syntax_tree& ast,
            h32<ast_node> parent,
            const span<const h32<ast_node>> inputs,
            dynamic_array<h32<ast_node>>& outputs) const
        {
            return uniform_binary_operator::generate(g,
                ast,
                parent,
                inputs,
                outputs,
                m_lhs,
                m_rhs,
                m_out,
                [](const uuid& outType) -> expected<ast_binary_operator_kind>
                {
                    if (outType == get_node_primitive_type_id<node_primitive_kind::f32>())
                    {
                        return ast_binary_operator_kind::add_f32;
                    }

                    if (outType == get_node_primitive_type_id<node_primitive_kind::vec3>())
                    {
                        return ast_binary_operator_kind::add_vec3;
                    }

                    return "Unhandled output type"_err;
                });
        }
    };

    class mul_operator final : public binary_operator_base<mul_operator>
    {
    public:
        static constexpr uuid id = "f8b0b90c-3f18-4235-b694-c45f9657a317"_uuid;
        static constexpr cstring_view name = "Multiply";

        void on_input_change_impl(const node_graph_context& g) const
        {
            constexpr uuid defaultType = get_node_primitive_type_id<node_primitive_kind::f32>();

            uniform_binary_operator::on_input_change(g, m_lhs, m_rhs, m_out, defaultType);
        }

        bool generate(const node_graph_context& g,
            abstract_syntax_tree& ast,
            h32<ast_node> parent,
            const span<const h32<ast_node>> inputs,
            dynamic_array<h32<ast_node>>& outputs) const
        {
            return uniform_binary_operator::generate(g,
                ast,
                parent,
                inputs,
                outputs,
                m_lhs,
                m_rhs,
                m_out,
                [](const uuid& outType) -> expected<ast_binary_operator_kind>
                {
                    if (outType == get_node_primitive_type_id<node_primitive_kind::f32>())
                    {
                        return ast_binary_operator_kind::mul_f32;
                    }

                    if (outType == get_node_primitive_type_id<node_primitive_kind::vec3>())
                    {
                        return ast_binary_operator_kind::mul_vec3;
                    }

                    return "Unhandled output type"_err;
                });
        }
    };

    class sub_operator final : public binary_operator_base<sub_operator>
    {
    public:
        static constexpr uuid id = "b6389ddf-70d6-4e2a-adb7-9261c0b325bb"_uuid;
        static constexpr cstring_view name = "Subtract";

        void on_input_change_impl(const node_graph_context& g) const
        {
            constexpr uuid defaultType = get_node_primitive_type_id<node_primitive_kind::f32>();

            uniform_binary_operator::on_input_change(g, m_lhs, m_rhs, m_out, defaultType);
        }

        bool generate(const node_graph_context& g,
            abstract_syntax_tree& ast,
            h32<ast_node> parent,
            const span<const h32<ast_node>> inputs,
            dynamic_array<h32<ast_node>>& outputs) const
        {
            return uniform_binary_operator::generate(g,
                ast,
                parent,
                inputs,
                outputs,
                m_lhs,
                m_rhs,
                m_out,
                [](const uuid& outType) -> expected<ast_binary_operator_kind>
                {
                    if (outType == get_node_primitive_type_id<node_primitive_kind::f32>())
                    {
                        return ast_binary_operator_kind::sub_f32;
                    }

                    if (outType == get_node_primitive_type_id<node_primitive_kind::vec3>())
                    {
                        return ast_binary_operator_kind::sub_vec3;
                    }

                    return "Unhandled output type"_err;
                });
        }
    };

    class div_operator final : public binary_operator_base<div_operator>
    {
    public:
        static constexpr uuid id = "7da0dac7-f167-4dfe-b77a-747d6b16766b"_uuid;
        static constexpr cstring_view name = "Divide";

        void on_input_change_impl(const node_graph_context& g) const
        {
            constexpr uuid defaultType = get_node_primitive_type_id<node_primitive_kind::f32>();

            uniform_binary_operator::on_input_change(g, m_lhs, m_rhs, m_out, defaultType);
        }

        bool generate(const node_graph_context& g,
            abstract_syntax_tree& ast,
            h32<ast_node> parent,
            const span<const h32<ast_node>> inputs,
            dynamic_array<h32<ast_node>>& outputs) const
        {
            return uniform_binary_operator::generate(g,
                ast,
                parent,
                inputs,
                outputs,
                m_lhs,
                m_rhs,
                m_out,
                [](const uuid& outType) -> expected<ast_binary_operator_kind>
                {
                    if (outType == get_node_primitive_type_id<node_primitive_kind::f32>())
                    {
                        return ast_binary_operator_kind::div_f32;
                    }

                    if (outType == get_node_primitive_type_id<node_primitive_kind::vec3>())
                    {
                        return ast_binary_operator_kind::div_vec3;
                    }

                    return "Unhandled output type"_err;
                });
        }
    };
}