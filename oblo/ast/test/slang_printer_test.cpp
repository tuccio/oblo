#include <oblo/ast/abstract_syntax_tree.hpp>
#include <oblo/ast/slang_printer.hpp>
#include <oblo/core/string/string_builder.hpp>

#include <gtest/gtest.h>

namespace oblo
{
    TEST(slang_printer, emits_function_with_member_access_and_assignment)
    {
        abstract_syntax_tree ast;
        ast.init();

        const h32 root = ast.get_root();
        const h32 fn = ast.add_node(root, ast_function_declaration{.name = "particle_update", .returnType = "void"});
        ast.add_node(fn, ast_function_parameter{.name = "p", .type = "Particle", .qualifier = "inout"});
        ast.add_node(fn, ast_function_parameter{.name = "dt", .type = "f32"});

        const h32 body = ast.add_node(fn, ast_function_body{});

        // p.position = (p.position + (p.velocity * dt));
        const h32 assign = ast.add_node(body, ast_assignment{});

        const h32 lhs = ast.add_node(assign, ast_member_access{.member = "position"});
        ast.add_node(lhs, ast_variable_reference{.name = "p"});

        const h32 add = ast.add_node(assign, ast_binary_operator{.op = ast_binary_operator_kind::add_vec3});

        const h32 rhsPos = ast.add_node(add, ast_member_access{.member = "position"});
        ast.add_node(rhsPos, ast_variable_reference{.name = "p"});

        const h32 mul = ast.add_node(add, ast_binary_operator{.op = ast_binary_operator_kind::mul_vec3});
        const h32 rhsVel = ast.add_node(mul, ast_member_access{.member = "velocity"});
        ast.add_node(rhsVel, ast_variable_reference{.name = "p"});
        ast.add_node(mul, ast_variable_reference{.name = "dt"});

        string_builder out;
        const slang_printer printer;
        const auto res = printer.emit(ast, out);
        ASSERT_TRUE(res) << res.error().message;

        const string_view expected = "void particle_update(inout Particle p, float dt)\n"
                                     "{\n"
                                     "    p.position = (p.position + (p.velocity * dt));\n"
                                     "}\n\n";

        EXPECT_EQ(out.view(), expected);
    }

    TEST(slang_printer, emits_if_statement_and_return)
    {
        abstract_syntax_tree ast;
        ast.init();

        const h32 root = ast.get_root();
        const h32 fn = ast.add_node(root, ast_function_declaration{.name = "check_kill", .returnType = "void"});
        ast.add_node(fn, ast_function_parameter{.name = "p", .type = "Particle", .qualifier = "inout"});
        ast.add_node(fn, ast_function_parameter{.name = "alive", .type = "bool", .qualifier = "inout"});

        const h32 body = ast.add_node(fn, ast_function_body{});
        const h32 ifStmt = ast.add_node(body, ast_if_statement{});

        const h32 cond = ast.add_node(ifStmt, ast_binary_operator{.op = ast_binary_operator_kind::lt});
        const h32 posY = ast.add_node(cond, ast_member_access{.member = "y"});
        const h32 pos = ast.add_node(posY, ast_member_access{.member = "position"});
        ast.add_node(pos, ast_variable_reference{.name = "p"});
        ast.add_node(cond, ast_f32_constant{.value = 0.f});

        const h32 thenBlock = ast.add_node(ifStmt, ast_compound{});
        const h32 killAssign = ast.add_node(thenBlock, ast_assignment{});
        ast.add_node(killAssign, ast_variable_reference{.name = "alive"});
        ast.add_node(killAssign, ast_bool_constant{.value = false});
        ast.add_node(thenBlock, ast_return_statement{});

        string_builder out;
        const slang_printer printer;
        const auto res = printer.emit(ast, out);
        ASSERT_TRUE(res) << res.error().message;

        const string_view expected = "void check_kill(inout Particle p, inout bool alive)\n"
                                     "{\n"
                                     "    if ((p.position.y < 0.0f))\n"
                                     "    {\n"
                                     "        alive = false;\n"
                                     "        return;\n"
                                     "    }\n"
                                     "}\n\n";

        EXPECT_EQ(out.view(), expected);
    }

    TEST(slang_printer, emits_variable_decl_and_type_mapping)
    {
        abstract_syntax_tree ast;
        ast.init();

        const h32 root = ast.get_root();
        const h32 fn = ast.add_node(root, ast_function_declaration{.name = "make_color", .returnType = "vec4"});
        const h32 body = ast.add_node(fn, ast_function_body{});

        const h32 decl = ast.add_node(body, ast_variable_declaration{.name = "c"});
        const h32 def = ast.add_node(decl, ast_variable_definition{});
        const h32 ctor = ast.add_node(def, ast_construct_type{.type = "vec4"});
        ast.add_node(ctor, ast_f32_constant{.value = 1.f});
        ast.add_node(ctor, ast_f32_constant{.value = 0.5f});
        ast.add_node(ctor, ast_f32_constant{.value = 0.f});
        ast.add_node(ctor, ast_f32_constant{.value = 1.f});

        const h32 ret = ast.add_node(body, ast_return_statement{});
        ast.add_node(ret, ast_variable_reference{.name = "c"});

        string_builder out;
        const slang_printer printer;
        const auto res = printer.emit(ast, out);
        ASSERT_TRUE(res) << res.error().message;

        const string_view expected = "float4 make_color()\n"
                                     "{\n"
                                     "    var c = float4(1.0f, 0.5f, 0.0f, 1.0f);\n"
                                     "    return c;\n"
                                     "}\n\n";

        EXPECT_EQ(out.view(), expected);
    }

    TEST(slang_printer, maps_type_names)
    {
        EXPECT_EQ(slang_printer::map_type_name("f32"), "float");
        EXPECT_EQ(slang_printer::map_type_name("f64"), "double");
        EXPECT_EQ(slang_printer::map_type_name("i32"), "int");
        EXPECT_EQ(slang_printer::map_type_name("u32"), "uint");
        EXPECT_EQ(slang_printer::map_type_name("vec2"), "float2");
        EXPECT_EQ(slang_printer::map_type_name("vec3"), "float3");
        EXPECT_EQ(slang_printer::map_type_name("vec4"), "float4");
        EXPECT_EQ(slang_printer::map_type_name("bool"), "bool");
        EXPECT_EQ(slang_printer::map_type_name("Particle"), "Particle");
    }
}
