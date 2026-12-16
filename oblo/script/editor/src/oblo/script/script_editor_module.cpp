#include <oblo/asset/any_asset.hpp>
#include <oblo/asset/asset_registry.hpp>
#include <oblo/asset/providers/native_asset_provider.hpp>
#include <oblo/ast/abstract_syntax_tree.hpp>
#include <oblo/core/formatters/uuid_formatter.hpp>
#include <oblo/core/service_registry.hpp>
#include <oblo/editor/providers/asset_editor_provider.hpp>
#include <oblo/editor/providers/service_provider.hpp>
#include <oblo/editor/service_context.hpp>
#include <oblo/editor/services/asset_editor.hpp>
#include <oblo/editor/services/editor_directories.hpp>
#include <oblo/editor/ui/ui_shell.hpp>
#include <oblo/log/log.hpp>
#include <oblo/modules/module_initializer.hpp>
#include <oblo/modules/module_interface.hpp>
#include <oblo/modules/module_manager.hpp>
#include <oblo/modules/utility/registration.hpp>
#include <oblo/nodes/editor/node_editor.hpp>
#include <oblo/script/assets/script_graph.hpp>
#include <oblo/script/assets/traits.hpp>

namespace oblo::editor
{
    namespace
    {
        void draw_ast_node(ui::context& u, string_builder& builder, const abstract_syntax_tree& ast, h32<ast_node> node)
        {
            // If the node has children, open a tree node
            builder.clear().format("Node {}", node.value);

            const auto& nodeData = ast.get(node);

            switch (nodeData.kind)
            {
            case ast_node_kind::root:
                builder.format(" [root]");
                break;

            case ast_node_kind::compound:
                builder.format(" [compound]");
                break;

            case ast_node_kind::construct_type:
                builder.format(" [construct: {}]", nodeData.node.constructType.type);
                break;

            case ast_node_kind::function_declaration:
                builder.format(" [f_decl: {}]", nodeData.node.functionDecl.name);
                break;

            case ast_node_kind::function_body:
                builder.format(" [f_body]");
                break;

            case ast_node_kind::function_parameter:
                builder.format(" [f_param: {}]", nodeData.node.functionParameter.name);
                break;

            case ast_node_kind::function_argument:
                builder.format(" [f_arg: {}]", nodeData.node.functionArgument.name);
                break;

            case ast_node_kind::f32_constant:
                builder.format(" [f32: {}]", nodeData.node.f32.value);
                break;

            case ast_node_kind::u32_constant:
                builder.format(" [u32: {}]", nodeData.node.u32.value);
                break;

            case ast_node_kind::i32_constant:
                builder.format(" [i32: {}]", nodeData.node.i32.value);
                break;

            case ast_node_kind::string_constant:
                builder.format(" [string: \"{}\"]", nodeData.node.string.value);
                break;

            case ast_node_kind::function_call:
                builder.format(" [call: {}]", nodeData.node.functionCall.name);
                break;

            case ast_node_kind::binary_operator:
                builder.format(" [binop: {}]", u32(nodeData.node.binaryOp.op));
                break;

            case ast_node_kind::variable_declaration:
                builder.format(" [var_decl: {}]", nodeData.node.varDecl.name);
                break;

            case ast_node_kind::variable_definition:
                builder.format(" [var_def]");
                break;

            case ast_node_kind::variable_reference:
                builder.format(" [var_ref: {}]", nodeData.node.varRef.name);
                break;
            default:
                break;
            }

            auto children = ast.children(node);
            const bool hasChildren = children.begin() != children.end();
            const ui::layout_id nodeId = u.make_id(node.value);

            if (hasChildren)
            {
                if (ui::tree_node(u, nodeId, builder.as<hashed_string_view>(), {.defaultOpen = true}))
                {
                    for (const h32 child : children)
                    {
                        draw_ast_node(u, builder, ast, child);
                    }

                    ui::tree_pop(u);
                }
            }
            else
            {
                ui::tree_node(u, nodeId, builder.as<hashed_string_view>(), {.leaf = true});
            }
        }

        class script_graph_window
        {
        public:
            script_graph_window(asset_registry& assetRegistry, uuid assetId) :
                m_assetRegistry{assetRegistry}, m_assetId{assetId}
            {
                string_builder sb;
                sb.format("script_editor_{}", assetId);
                m_panelId = sb.as<string>();
                m_title = "Node Editor";
            }

            bool init(const window_update_context&)
            {
                auto asset = m_assetRegistry.load_asset(m_assetId);

                if (!asset)
                {
                    return false;
                }

                m_asset = std::move(*asset);
                auto* const sg = m_asset.as<script_graph>();

                if (!sg)
                {
                    return false;
                }

                m_editor.init(*sg);

                return true;
            }

            bool update(const window_update_context& ctx)
            {
                bool isOpen = true;
                auto* const shell = ctx.services.find<ui_shell>();
                if (!shell)
                {
                    return isOpen;
                }

                const hashed_string_view panelId{m_panelId};

                if (shell->begin_panel(panelId, m_title, &isOpen, ui::dock_zone::none, {960.f, 640.f}))
                {
                    ui::context& u = shell->ui();
                    const ui::theme& t = u.get_theme();
                    const ui::rect panelRect = shell->current_panel_rect();
                    constexpr f32 barH = 32.f;

                    const ui::context::id_scope editorScope{u, panelId.as<string_view>()};

                    {
                        auto bar = ui::container_builder{}
                                       .direction(ui::layout_direction::left_to_right)
                                       .width(ui::percent_size(1.f))
                                       .height(ui::fixed_size(barH))
                                       .background_color(t.panelBg)
                                       .padding({8.f, 8.f, 0.f, 0.f})
                                       .gap(6.f)
                                       .align_y(ui::alignment_y::center)
                                       .build(u.get_layout());

                        const auto toolbarButton =
                            [&](ui::layout_id id, hashed_string_view label, bool active, auto&& drawIcon) -> bool
                        {
                            const bool hov = u.is_hovered(id);
                            const bool pressed = u.is_active(id);

                            const ui::color bg = active
                                ? ui::color{t.accent.r, t.accent.g, t.accent.b, hov ? 0.28f : 0.20f}
                                : (pressed ? t.frameBgActive
                                           : (hov ? t.frameBgHovered : ui::color{1.f, 1.f, 1.f, 0.04f}));
                            const ui::color border = active ? ui::color{t.accent.r, t.accent.g, t.accent.b, 0.55f}
                                                            : (hov ? ui::color{1.f, 1.f, 1.f, 0.16f} : t.border);
                            const ui::color fg = (active || hov) ? t.text : t.textDisabled;

                            u.push_id(id.value);
                            const ui::layout_id iconId = u.make_id("icon");
                            u.pop_id();

                            {
                                auto pill = ui::container_builder{}
                                                .id(id)
                                                .direction(ui::layout_direction::left_to_right)
                                                .width(ui::fit_size())
                                                .height(ui::fixed_size(22.f))
                                                .background_color(bg)
                                                .border_color(border)
                                                .border_width(1.f)
                                                .corner_radius(5.f)
                                                .padding({8.f, 9.f, 0.f, 0.f})
                                                .gap(6.f)
                                                .align_y(ui::alignment_y::center)
                                                .build(u.get_layout());

                                {
                                    auto iconSlot = ui::container_builder{}
                                                        .id(iconId)
                                                        .width(ui::fixed_size(12.f))
                                                        .height(ui::fixed_size(12.f))
                                                        .build(u.get_layout());
                                }

                                ui::rect iconRect{};
                                if (u.get_last_frame_rect(iconId, iconRect))
                                {
                                    drawIcon(iconRect, fg);
                                }

                                ui::label(u, {}, label, {.textColor = fg});
                            }

                            return u.was_clicked(id);
                        };

                        const auto drawSaveIcon = [&](const ui::rect& r, ui::color col)
                        {
                            const f32 l = r.x + 1.f;
                            const f32 top = r.y + 1.f;
                            const f32 ri = r.x + r.width - 1.f;
                            const f32 b = r.y + r.height - 1.f;
                            const f32 notch = 3.f;

                            u.draw_line({l, top}, {ri - notch, top}, col, 1.2f);
                            u.draw_line({ri - notch, top}, {ri, top + notch}, col, 1.2f);
                            u.draw_line({ri, top + notch}, {ri, b}, col, 1.2f);
                            u.draw_line({ri, b}, {l, b}, col, 1.2f);
                            u.draw_line({l, b}, {l, top}, col, 1.2f);

                            u.draw_line({l + 2.5f, top}, {l + 2.5f, top + 3.5f}, col, 1.1f);
                            u.draw_line({l + 2.5f, top + 3.5f}, {ri - 3.5f, top + 3.5f}, col, 1.1f);
                            u.draw_line({ri - 3.5f, top + 3.5f}, {ri - 3.5f, top}, col, 1.1f);

                            u.draw_line({l + 2.5f, b}, {l + 2.5f, b - 4.f}, col, 1.1f);
                            u.draw_line({l + 2.5f, b - 4.f}, {ri - 2.5f, b - 4.f}, col, 1.1f);
                            u.draw_line({ri - 2.5f, b - 4.f}, {ri - 2.5f, b}, col, 1.1f);
                        };

                        const auto drawAstIcon = [&](const ui::rect& r, ui::color col)
                        {
                            const f32 cx = r.x + r.width * 0.5f;
                            const f32 topY = r.y + 2.5f;
                            const f32 midY = r.y + r.height * 0.52f;
                            const f32 botY = r.y + r.height - 2.5f;
                            const f32 lx = r.x + 2.5f;
                            const f32 rx = r.x + r.width - 2.5f;

                            u.draw_line({cx, topY + 1.5f}, {cx, midY}, col, 1.2f);
                            u.draw_line({lx, midY}, {rx, midY}, col, 1.2f);
                            u.draw_line({lx, midY}, {lx, botY - 1.5f}, col, 1.2f);
                            u.draw_line({rx, midY}, {rx, botY - 1.5f}, col, 1.2f);

                            const auto drawNode = [&](vec2 center)
                            {
                                ui::draw_command cmd{};
                                cmd.kind = ui::draw_command_kind::rect;
                                cmd.fill = col;
                                cmd.rect = {
                                    .bounds = {center.x - 1.75f, center.y - 1.75f, 3.5f, 3.5f},
                                    .cornerRadius = vec4::splat(1.75f),
                                };
                                u.add_draw_command(cmd);
                            };

                            drawNode({cx, topY});
                            drawNode({lx, botY});
                            drawNode({rx, botY});
                        };

                        if (toolbarButton(u.make_id("ne_save"), "Save"_hsv, false, drawSaveIcon))
                        {
                            if (!save_asset(m_assetRegistry))
                            {
                                log::error("Failed to save asset {}", m_assetId);
                            }
                        }

                        if (toolbarButton(u.make_id("ne_ast"), "AST"_hsv, m_showAst, drawAstIcon))
                        {
                            auto* const sg = m_asset.as<script_graph>();

                            if (sg)
                            {
                                abstract_syntax_tree ast;

                                if (!sg->generate_ast(ast))
                                {
                                    log::error("Failed to generate AST");
                                }

                                m_ast = std::move(ast);
                                m_showAst = true;
                            }
                        }
                    }

                    u.draw_line({panelRect.x, panelRect.y + barH - 0.5f},
                        {panelRect.x + panelRect.width, panelRect.y + barH - 0.5f},
                        t.border,
                        1.f);

                    const ui::rect dockRect{
                        panelRect.x,
                        panelRect.y + barH,
                        panelRect.width,
                        max(panelRect.height - barH, 1.f),
                    };

                    const ui::layout_id graphPanelId = u.make_id("graph");
                    const ui::layout_id astPanelId = u.make_id("ast");

                    if (!m_dockSpace.find_panel_leaf(graphPanelId))
                    {
                        m_dockSpace.add_panel(graphPanelId, "Graph"_hsv, {}, ui::dock_zone::center, false);
                    }

                    if (m_showAst && !m_dockSpace.find_panel_leaf(astPanelId))
                    {
                        m_dockSpace.add_panel(astPanelId, "Visualize AST"_hsv, {}, ui::dock_zone::right, true);
                    }

                    m_dockSpace.begin_dock_space(u, dockRect);

                    if (m_showAst && !m_dockSpace.find_panel_leaf(astPanelId))
                    {
                        m_showAst = false;
                    }

                    for (const auto& vp : m_dockSpace.get_visible_panels())
                    {
                        if (vp.panelId == graphPanelId)
                        {
                            m_editor.update(u, vp.contentRect);
                        }
                        else if (vp.panelId == astPanelId && m_showAst)
                        {
                            auto astBox = ui::container_builder{}
                                              .id(u.make_id("ast_panel"))
                                              .floating({
                                                  .offset = {vp.contentRect.x, vp.contentRect.y},
                                                  .anchorToViewport = true,
                                              })
                                              .width(ui::fixed_size(vp.contentRect.width))
                                              .height(ui::fixed_size(vp.contentRect.height))
                                              .background_color(u.get_theme().panelBg)
                                              .clip_children(true)
                                              .build(u.get_layout());

                            auto scroll = ui::scroll_area(u,
                                u.make_id("ast_scroll"),
                                {.width = ui::percent_size(1.f), .height = ui::percent_size(1.f)});

                            if (m_ast.is_initialized())
                            {
                                const h32 root = m_ast.get_root();
                                string_builder builder;
                                draw_ast_node(u, builder, m_ast, root);
                            }
                            else
                            {
                                ui::label(u, {}, "AST is empty."_hsv);
                            }
                        }
                    }

                    m_dockSpace.end_dock_space(u);

                    shell->end_panel();
                }

                if (!isOpen)
                {
                    shell->remove_panel(panelId);
                }

                return isOpen;
            }

            expected<> save_asset(asset_registry& reg) const
            {
                return reg.save_asset(m_asset, m_assetId);
            }

        private:
            asset_registry& m_assetRegistry;
            uuid m_assetId;
            string m_panelId;
            string m_title;
            any_asset m_asset;
            node_editor m_editor;
            ui::dock_space m_dockSpace;
            abstract_syntax_tree m_ast;
            bool m_showAst{false};
        };

        class script_editor final : public asset_editor
        {
        public:
            expected<> open(
                window_manager& wm, asset_registry& assetRegistry, window_handle parent, uuid assetId) override
            {
                m_window = wm.create_child_window<script_graph_window>(parent, {}, {}, assetRegistry, assetId);

                if (!m_window)
                {
                    return "Editor operation failed"_err;
                }

                return no_error;
            }

            void close(window_manager& wm) override
            {
                wm.destroy_window(m_window);
                m_window = {};
            }

            expected<> save(window_manager& wm, asset_registry& assetRegistry) override
            {
                if (auto* const w = wm.try_access<script_graph_window>(m_window))
                {
                    return w->save_asset(assetRegistry);
                }

                return "Editor operation failed"_err;
            }

            window_handle get_window() const override
            {
                return m_window;
            }

        private:
            window_handle m_window{};
        };

        class script_asset_editor_provider final : public asset_editor_provider
        {
            void fetch(deque<asset_editor_descriptor>& out) const override
            {
                out.push_back(asset_editor_descriptor{.assetType = asset_type<script_graph>,
                    .category = "Script",
                    .name = "Script Graph",
                    .createEditor = []() -> unique_ptr<asset_editor> { return allocate_unique<script_editor>(); }});
            }
        };
    }

    class script_editor_module final : public module_interface
    {
    public:
        bool startup(const module_initializer& initializer) override;
        void shutdown() override;
        bool finalize() override;
    };

    bool script_editor_module::startup(const module_initializer& initializer)
    {
        initializer.services->add<script_asset_editor_provider>().as<asset_editor_provider>().unique();

        return true;
    }

    void script_editor_module::shutdown() {}

    bool script_editor_module::finalize()
    {
        return true;
    }
}

OBLO_MODULE_REGISTER(oblo::editor::script_editor_module)