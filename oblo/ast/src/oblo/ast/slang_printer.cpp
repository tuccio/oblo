#include <oblo/ast/slang_printer.hpp>

#include <oblo/ast/abstract_syntax_tree.hpp>
#include <oblo/core/buffered_array.hpp>
#include <oblo/core/unreachable.hpp>

namespace oblo
{
    namespace
    {
        string_view binary_op_symbol(ast_binary_operator_kind op)
        {
            switch (op)
            {
            case ast_binary_operator_kind::add_f32:
            case ast_binary_operator_kind::add_i32:
            case ast_binary_operator_kind::add_u32:
            case ast_binary_operator_kind::add_vec2:
            case ast_binary_operator_kind::add_vec3:
            case ast_binary_operator_kind::add_vec4:
                return "+";
            case ast_binary_operator_kind::sub_f32:
            case ast_binary_operator_kind::sub_i32:
            case ast_binary_operator_kind::sub_u32:
            case ast_binary_operator_kind::sub_vec2:
            case ast_binary_operator_kind::sub_vec3:
            case ast_binary_operator_kind::sub_vec4:
                return "-";
            case ast_binary_operator_kind::mul_f32:
            case ast_binary_operator_kind::mul_i32:
            case ast_binary_operator_kind::mul_u32:
            case ast_binary_operator_kind::mul_vec2:
            case ast_binary_operator_kind::mul_vec3:
            case ast_binary_operator_kind::mul_vec4:
                return "*";
            case ast_binary_operator_kind::div_f32:
            case ast_binary_operator_kind::div_i32:
            case ast_binary_operator_kind::div_u32:
            case ast_binary_operator_kind::div_vec2:
            case ast_binary_operator_kind::div_vec3:
            case ast_binary_operator_kind::div_vec4:
                return "/";
            case ast_binary_operator_kind::lt:
                return "<";
            case ast_binary_operator_kind::le:
                return "<=";
            case ast_binary_operator_kind::gt:
                return ">";
            case ast_binary_operator_kind::ge:
                return ">=";
            case ast_binary_operator_kind::eq:
                return "==";
            case ast_binary_operator_kind::ne:
                return "!=";
            case ast_binary_operator_kind::logical_and:
                return "&&";
            case ast_binary_operator_kind::logical_or:
                return "||";
            }

            unreachable();
        }

        string_view unary_op_symbol(ast_unary_operator_kind op)
        {
            switch (op)
            {
            case ast_unary_operator_kind::negate:
                return "-";
            case ast_unary_operator_kind::logical_not:
                return "!";
            }

            unreachable();
        }

        class printer_context
        {
        public:
            printer_context(const abstract_syntax_tree& ast, string_builder& out, const slang_printer_options& opts) :
                m_ast{ast}, m_out{out}, m_opts{opts}
            {
            }

            expected<> emit_root()
            {
                const h32<ast_node> root = m_ast.get_root();

                for (const h32<ast_node> child : m_ast.children(root))
                {
                    if (const auto r = emit_top_level(child); !r)
                    {
                        return r;
                    }
                }

                return no_error;
            }

        private:
            void write_indent()
            {
                for (u32 i = 0; i < m_indentDepth; ++i)
                {
                    m_out.append(m_opts.indent);
                }
            }

            expected<> emit_top_level(h32<ast_node> nodeId)
            {
                const ast_node& n = m_ast.get(nodeId);

                switch (n.kind)
                {
                case ast_node_kind::comment:
                    write_indent();
                    m_out.format("// {}\n", string_view{n.node.comment.comment});
                    return no_error;

                case ast_node_kind::function_declaration:
                    return emit_function(nodeId);

                case ast_node_kind::type_declaration:
                    return no_error;

                default:
                    return "Unsupported top-level AST node in slang_printer"_err;
                }
            }

            expected<> emit_function(h32<ast_node> funcId)
            {
                const ast_node& funcNode = m_ast.get(funcId);
                buffered_array<h32<ast_node>, 8> params;
                h32<ast_node> body{};

                for (const h32<ast_node> child : m_ast.children(funcId))
                {
                    const ast_node& c = m_ast.get(child);

                    if (c.kind == ast_node_kind::function_parameter)
                    {
                        params.push_back(child);
                    }
                    else if (c.kind == ast_node_kind::function_body)
                    {
                        body = child;
                    }
                }

                write_indent();
                m_out.format("{} {}(",
                    slang_printer::map_type_name(string_view{funcNode.node.functionDecl.returnType}),
                    string_view{funcNode.node.functionDecl.name});

                for (usize i = 0; i < params.size(); ++i)
                {
                    if (i > 0)
                    {
                        m_out.append(", ");
                    }

                    const auto& p = m_ast.get(params[i]).node.functionParameter;

                    if (!p.qualifier.empty())
                    {
                        m_out.format("{} ", string_view{p.qualifier});
                    }

                    m_out.format("{} {}", slang_printer::map_type_name(string_view{p.type}), string_view{p.name});
                }

                if (!body)
                {
                    m_out.append(");\n");
                    return no_error;
                }

                m_out.append(")\n");
                write_indent();
                m_out.append("{\n");
                ++m_indentDepth;

                for (const h32<ast_node> child : m_ast.children(body))
                {
                    if (const auto r = emit_statement(child); !r)
                    {
                        return r;
                    }
                }

                --m_indentDepth;
                write_indent();
                m_out.append("}\n\n");
                return no_error;
            }

            expected<> emit_block_children(h32<ast_node> blockId)
            {
                for (const h32<ast_node> child : m_ast.children(blockId))
                {
                    if (const auto r = emit_statement(child); !r)
                    {
                        return r;
                    }
                }

                return no_error;
            }

            expected<> emit_statement(h32<ast_node> nodeId)
            {
                const ast_node& n = m_ast.get(nodeId);

                switch (n.kind)
                {
                case ast_node_kind::comment:
                    write_indent();
                    m_out.format("// {}\n", string_view{n.node.comment.comment});
                    return no_error;

                case ast_node_kind::compound:
                    return emit_block_children(nodeId);

                case ast_node_kind::variable_declaration: {
                    write_indent();
                    m_out.format("var {}", string_view{n.node.varDecl.name});

                    h32<ast_node> def{};

                    for (const h32<ast_node> child : m_ast.children(nodeId))
                    {
                        if (m_ast.get(child).kind == ast_node_kind::variable_definition)
                        {
                            def = child;
                            break;
                        }
                    }

                    if (def)
                    {
                        const h32<ast_node> initExpr = m_ast.child_next(def, {});

                        if (!initExpr)
                        {
                            return "variable_definition missing initializer expression"_err;
                        }

                        m_out.append(" = ");

                        if (const auto r = emit_expression(initExpr); !r)
                        {
                            return r;
                        }
                    }

                    m_out.append(";\n");
                    return no_error;
                }

                case ast_node_kind::assignment: {
                    const h32<ast_node> lhs = m_ast.child_next(nodeId, {});
                    const h32<ast_node> rhs = lhs ? m_ast.child_next(nodeId, lhs) : h32<ast_node>{};

                    if (!lhs || !rhs)
                    {
                        return "assignment node requires lhs and rhs children"_err;
                    }

                    write_indent();

                    if (const auto r = emit_expression(lhs); !r)
                    {
                        return r;
                    }

                    m_out.append(" = ");

                    if (const auto r = emit_expression(rhs); !r)
                    {
                        return r;
                    }

                    m_out.append(";\n");
                    return no_error;
                }

                case ast_node_kind::return_statement: {
                    write_indent();
                    const h32<ast_node> valueExpr = m_ast.child_next(nodeId, {});

                    if (valueExpr)
                    {
                        m_out.append("return ");

                        if (const auto r = emit_expression(valueExpr); !r)
                        {
                            return r;
                        }

                        m_out.append(";\n");
                    }
                    else
                    {
                        m_out.append("return;\n");
                    }

                    return no_error;
                }

                case ast_node_kind::if_statement: {
                    const h32<ast_node> condExpr = m_ast.child_next(nodeId, {});
                    const h32<ast_node> thenBlock = condExpr ? m_ast.child_next(nodeId, condExpr) : h32<ast_node>{};
                    const h32<ast_node> elseBlock = thenBlock ? m_ast.child_next(nodeId, thenBlock) : h32<ast_node>{};

                    if (!condExpr || !thenBlock)
                    {
                        return "if_statement requires condition and then branch"_err;
                    }

                    write_indent();
                    m_out.append("if (");

                    if (const auto r = emit_expression(condExpr); !r)
                    {
                        return r;
                    }

                    m_out.append(")\n");
                    write_indent();
                    m_out.append("{\n");
                    ++m_indentDepth;

                    if (const auto r = emit_statement(thenBlock); !r)
                    {
                        return r;
                    }

                    --m_indentDepth;
                    write_indent();
                    m_out.append("}\n");

                    if (elseBlock)
                    {
                        write_indent();
                        m_out.append("else\n");
                        write_indent();
                        m_out.append("{\n");
                        ++m_indentDepth;

                        if (const auto r = emit_statement(elseBlock); !r)
                        {
                            return r;
                        }

                        --m_indentDepth;
                        write_indent();
                        m_out.append("}\n");
                    }

                    return no_error;
                }

                default:
                    write_indent();

                    if (const auto r = emit_expression(nodeId); !r)
                    {
                        return r;
                    }

                    m_out.append(";\n");
                    return no_error;
                }
            }

            expected<> emit_expression(h32<ast_node> nodeId)
            {
                const ast_node& n = m_ast.get(nodeId);

                switch (n.kind)
                {
                case ast_node_kind::bool_constant:
                    m_out.append(n.node.boolean.value ? "true" : "false");
                    return no_error;

                case ast_node_kind::i32_constant:
                    m_out.format("{}", n.node.i32.value);
                    return no_error;

                case ast_node_kind::u32_constant:
                    m_out.format("{}u", n.node.u32.value);
                    return no_error;

                case ast_node_kind::i64_constant:
                    m_out.format("{}", n.node.i64.value);
                    return no_error;

                case ast_node_kind::u64_constant:
                    m_out.format("{}u", n.node.u64.value);
                    return no_error;

                case ast_node_kind::f32_constant: {
                    string_builder tmp;
                    tmp.format("{:.9g}", n.node.f32.value);
                    const string_view s = tmp.as<string_view>();
                    m_out.append(s);
                    if (s.find('.') == string_view::npos && s.find('e') == string_view::npos &&
                        s.find('E') == string_view::npos)
                    {
                        m_out.append(".0");
                    }
                    m_out.append('f');
                    return no_error;
                }

                case ast_node_kind::f64_constant:
                    m_out.format("{:.17g}", n.node.f64.value);
                    return no_error;

                case ast_node_kind::string_constant:
                    m_out.format("\"{}\"", string_view{n.node.string.value});
                    return no_error;

                case ast_node_kind::variable_reference:
                    m_out.append(string_view{n.node.varRef.name});
                    return no_error;

                case ast_node_kind::member_access: {
                    const h32<ast_node> objectExpr = m_ast.child_next(nodeId, {});

                    if (!objectExpr)
                    {
                        return "member_access missing object expression"_err;
                    }

                    if (const auto r = emit_expression(objectExpr); !r)
                    {
                        return r;
                    }

                    m_out.format(".{}", string_view{n.node.memberAccess.member});
                    return no_error;
                }

                case ast_node_kind::unary_operator: {
                    const h32<ast_node> operand = m_ast.child_next(nodeId, {});

                    if (!operand)
                    {
                        return "unary_operator missing operand"_err;
                    }

                    m_out.format("({}", unary_op_symbol(n.node.unaryOp.op));

                    if (const auto r = emit_expression(operand); !r)
                    {
                        return r;
                    }

                    m_out.append(')');
                    return no_error;
                }

                case ast_node_kind::binary_operator: {
                    const h32<ast_node> lhs = m_ast.child_next(nodeId, {});
                    const h32<ast_node> rhs = lhs ? m_ast.child_next(nodeId, lhs) : h32<ast_node>{};

                    if (!lhs || !rhs)
                    {
                        return "binary_operator requires lhs and rhs operands"_err;
                    }

                    m_out.append('(');

                    if (const auto r = emit_expression(lhs); !r)
                    {
                        return r;
                    }

                    m_out.format(" {} ", binary_op_symbol(n.node.binaryOp.op));

                    if (const auto r = emit_expression(rhs); !r)
                    {
                        return r;
                    }

                    m_out.append(')');
                    return no_error;
                }

                case ast_node_kind::construct_type: {
                    m_out.format("{}(", slang_printer::map_type_name(string_view{n.node.constructType.type}));
                    bool first = true;

                    for (const h32<ast_node> child : m_ast.children(nodeId))
                    {
                        if (!first)
                        {
                            m_out.append(", ");
                        }

                        first = false;

                        const ast_node& argNode = m_ast.get(child);
                        const h32<ast_node> expr =
                            argNode.kind == ast_node_kind::function_argument ? m_ast.child_next(child, {}) : child;

                        if (!expr)
                        {
                            return "construct_type argument missing expression"_err;
                        }

                        if (const auto r = emit_expression(expr); !r)
                        {
                            return r;
                        }
                    }

                    m_out.append(')');
                    return no_error;
                }

                case ast_node_kind::function_call: {
                    string_view fnName = string_view{n.node.functionCall.name};
                    if (fnName == "__intrin_sin_f32" || fnName == "__intrin_sin_vec3")
                    {
                        fnName = "sin";
                    }
                    else if (fnName == "__intrin_cos_f32" || fnName == "__intrin_cos_vec3")
                    {
                        fnName = "cos";
                    }
                    else if (fnName == "__intrin_tan_f32" || fnName == "__intrin_tan_vec3")
                    {
                        fnName = "tan";
                    }
                    else if (fnName == "__intrin_atan_f32" || fnName == "__intrin_atan_vec3")
                    {
                        fnName = "atan";
                    }

                    m_out.format("{}(", fnName);
                    bool first = true;

                    for (const h32<ast_node> child : m_ast.children(nodeId))
                    {
                        if (!first)
                        {
                            m_out.append(", ");
                        }

                        first = false;

                        const ast_node& argNode = m_ast.get(child);
                        const h32<ast_node> expr =
                            argNode.kind == ast_node_kind::function_argument ? m_ast.child_next(child, {}) : child;

                        if (!expr)
                        {
                            return "function_argument missing expression"_err;
                        }

                        if (const auto r = emit_expression(expr); !r)
                        {
                            return r;
                        }
                    }

                    m_out.append(')');
                    return no_error;
                }

                default:
                    return "Unsupported AST expression node in slang_printer"_err;
                }
            }

        private:
            const abstract_syntax_tree& m_ast;
            string_builder& m_out;
            const slang_printer_options& m_opts;
            u32 m_indentDepth{0};
        };
    }

    string_view slang_printer::map_type_name(string_view typeName)
    {
        if (typeName == "f32")
        {
            return "float";
        }
        if (typeName == "f64")
        {
            return "double";
        }
        if (typeName == "i32")
        {
            return "int";
        }
        if (typeName == "u32")
        {
            return "uint";
        }
        if (typeName == "vec2")
        {
            return "float2";
        }
        if (typeName == "vec3")
        {
            return "float3";
        }
        if (typeName == "vec4")
        {
            return "float4";
        }

        return typeName;
    }

    expected<> slang_printer::emit(
        const abstract_syntax_tree& ast, string_builder& out, const slang_printer_options& options) const
    {
        if (!ast.is_initialized())
        {
            return "AST is not initialized"_err;
        }

        printer_context ctx{ast, out, options};
        return ctx.emit_root();
    }
}
