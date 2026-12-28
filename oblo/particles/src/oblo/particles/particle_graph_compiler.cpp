#include <oblo/particles/particle_graph_compiler.hpp>

#include <oblo/ast/abstract_syntax_tree.hpp>
#include <oblo/ast/slang_printer.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/nodes/node_graph.hpp>
#include <oblo/particles/particle_nodes.hpp>

#include <cctype>

namespace oblo
{
    namespace
    {
        string make_event_fn_name(const uuid& id)
        {
            string_builder buf;
            buf.append("oblo_node_graph_fn_");

            char uuidBuf[36];

            for (const char c : id.format_to(uuidBuf))
            {
                buf.append(std::isalnum(static_cast<unsigned char>(c)) ? c : '_');
            }

            return buf.as<string>();
        }

        u64 fnv1a_hash64(string_view s)
        {
            u64 hash = 14695981039346656037ull;

            for (const char c : s)
            {
                hash ^= static_cast<u8>(c);
                hash *= 1099511628211ull;
            }

            return hash;
        }
    }

    expected<compiled_particle_module> particle_graph_compiler::compile(const node_graph& graph) const
    {
        abstract_syntax_tree ast;
        ast.init();

        if (const auto res = graph.generate_ast(ast); !res)
        {
            return res.error();
        }

        const string spawnGeneratedName = make_event_fn_name(particle_nodes::on_spawn_id);
        const string updateGeneratedName = make_event_fn_name(particle_nodes::on_update_id);

        bool hasSpawn = false;
        bool hasUpdate = false;

        // Rewrite generated event function signatures to match the particle shader template contract.
        const h32<ast_node> root = ast.get_root();

        for (const h32<ast_node> child : ast.children(root))
        {
            ast_node& n = ast.get(child);

            if (n.kind != ast_node_kind::function_declaration)
            {
                continue;
            }

            if (string_view{n.node.functionDecl.name} == spawnGeneratedName.as<string_view>())
            {
                hasSpawn = true;
                n.node.functionDecl.name = "particle_init"_hsv;
                ast.add_node_first(child,
                    ast_function_parameter{.name = "params"_hsv, .type = "particle_frame_params"_hsv});
                ast.add_node_first(child,
                    ast_function_parameter{.name = "rng"_hsv, .type = "uint"_hsv, .qualifier = "inout"_hsv});
                ast.add_node_first(child,
                    ast_function_parameter{.name = "p"_hsv, .type = "particle"_hsv, .qualifier = "inout"_hsv});
            }
            else if (string_view{n.node.functionDecl.name} == updateGeneratedName.as<string_view>())
            {
                hasUpdate = true;
                n.node.functionDecl.name = "particle_update"_hsv;
                ast.add_node_first(child,
                    ast_function_parameter{.name = "params"_hsv, .type = "particle_frame_params"_hsv});
                ast.add_node_first(child,
                    ast_function_parameter{.name = "alive"_hsv, .type = "bool"_hsv, .qualifier = "inout"_hsv});
                ast.add_node_first(child,
                    ast_function_parameter{.name = "rng"_hsv, .type = "uint"_hsv, .qualifier = "inout"_hsv});
                ast.add_node_first(child,
                    ast_function_parameter{.name = "p"_hsv, .type = "particle"_hsv, .qualifier = "inout"_hsv});
            }
        }

        string_builder out;
        out.append("import particles.particle_common;\n\n");

        const slang_printer printer;

        if (const auto res = printer.emit(ast, out); !res)
        {
            return res.error();
        }

        if (!hasSpawn)
        {
            out.append("void particle_init(inout particle p, inout uint rng, particle_frame_params params)\n"
                       "{\n"
                       "}\n\n");
        }

        if (!hasUpdate)
        {
            out.append("void particle_update(inout particle p, inout uint rng, inout bool alive, "
                       "particle_frame_params params)\n"
                       "{\n"
                       "}\n\n");
        }

        compiled_particle_module result;
        result.slangSource = out.as<string>();
        result.contentHash = fnv1a_hash64(result.slangSource.as<string_view>());
        result.hasSpawnEvent = hasSpawn;
        result.hasUpdateEvent = hasUpdate;
        return result;
    }
}
