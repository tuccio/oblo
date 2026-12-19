#include <oblo/app/graphics_app.hpp>
#include <oblo/core/array_size.hpp>
#include <oblo/core/debug.hpp>
#include <oblo/core/finally.hpp>
#include <oblo/core/platform/core.hpp>
#include <oblo/core/span.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/core/time/clock.hpp>
#include <oblo/core/time/time.hpp>
#include <oblo/core/utility.hpp>
#include <oblo/input/input_event.hpp>
#include <oblo/input/input_queue.hpp>
#include <oblo/log/log.hpp>
#include <oblo/log/log_module.hpp>
#include <oblo/log/sinks/file_sink.hpp>
#include <oblo/math/vec2.hpp>
#include <oblo/math/vec2u.hpp>
#include <oblo/modules/module_manager.hpp>
#include <oblo/renderer/graph/frame_graph_registry.hpp>
#include <oblo/renderer/graph/frame_graph_template.hpp>
#include <oblo/renderer/renderer.hpp>
#include <oblo/ui/docking.hpp>
#include <oblo/ui/ui.hpp>
#include <oblo/vulkan/vulkan_engine_module.hpp>

#include <oblo/ui/renderer/ui_layout_atlas_cache.hpp>
#include <oblo/ui/renderer/ui_layout_graph.hpp>
#include <oblo/ui/renderer/ui_layout_render_node.hpp>

namespace oblo::ui
{
    namespace
    {
        // Stable layout ids. Grouping them here avoids magic numbers and accidental
        // collisions between sibling elements (ids must be unique per frame).
        constexpr u32 rootId = 1;
        constexpr u32 headerId = 2;
        constexpr u32 middleId = 3;
        constexpr u32 footerId = 6;

        constexpr u32 firstButtonId = 100;
        constexpr u32 numHeaderButtons = 4;

        constexpr u32 showPanelId = 700;
        constexpr u32 expandPanelId = 701;

        constexpr u32 firstSidebarItemId = 200;

        constexpr u32 animatedPanelId = 800;
        constexpr u32 animatedLabelId = 801;

        constexpr u32 applyId = 600;
        constexpr u32 closeId = 601;
        constexpr u32 statusId = 900;

        constexpr u32 comboEasingId = 3000;
        constexpr u32 radioDirectionId = 3200;
        constexpr u32 dirVerticalIdRaw = 3201;
        constexpr u32 dirHorizontalIdRaw = 3202;
        constexpr layout_id dirVerticalId{dirVerticalIdRaw};
        constexpr layout_id dirHorizontalId{dirHorizontalIdRaw};
        constexpr u32 sliderCornerLabelId = 3299;
        constexpr u32 sliderCornerId = 3300;

        constexpr hashed_string_view easing_names[] = {
            "Linear"_hsv,
            "Ease In"_hsv,
            "Ease Out"_hsv,
            "Ease In-Out"_hsv,
            "Ease In Back"_hsv,
            "Ease Out Back"_hsv,
            "Ease Out Elastic"_hsv,
            "Ease Out Bounce"_hsv,
        };

        ui::animation_config make_fade_scale_animation(time duration,
            easing_function easing = easing_function::ease_out)
        {
            return {
                .duration = duration,
                .easing = easing,
                .properties = bounding_box_properties | animation_property::background_color,
                .enter =
                    {
                        .setInitialState =
                            [](const animated_values& target, animation_properties)
                        {
                            animated_values out = target;
                            out.boundingBox.width *= 0.85f;
                            out.boundingBox.height *= 0.85f;
                            out.backgroundColor.a = 0.f;
                            return out;
                        },
                    },
                .exit =
                    {
                        .setFinalState =
                            [](const animated_values& initial, animation_properties)
                        {
                            animated_values out = initial;
                            out.backgroundColor.a = 0.f;
                            return out;
                        },
                    },
            };
        }
    }

    // A self-contained UI sandbox: it boots oblo's graphics engine + renderer on its own,
    // opens a dedicated window and renders the UI layout directly through a frame-graph
    // subgraph. No ECS world, no module registration, no editor required.
    class ui_layout_sandbox
    {
    public:
        bool init(vk::vulkan_engine_module& engine)
        {
            m_renderer = &engine.get_renderer();

            m_nodeRegistry.register_node<ui_layout_render_node>();
            m_graphTemplate = ui_layout_view::create(m_nodeRegistry);

            if (!m_app.init({.title = "UI Layout Sandbox", .windowWidth = 1280, .windowHeight = 720}) || !m_ui.init())
            {
                log::error("Failed to create the UI Layout sandbox window");
                return false;
            }

            m_app.set_input_queue(&m_inputQueue);

            const h32<dock_node> vpLeaf = m_dockSpace.add_panel({9001}, "Viewport"_hsv);
            const h32<dock_node> leftLeaf = m_dockSpace.add_panel({9002}, "Hierarchy"_hsv, vpLeaf, dock_zone::left);
            m_dockSpace.add_panel({9003}, "Inspector"_hsv, leftLeaf, dock_zone::center);
            m_dockSpace.add_panel({9004}, "Console"_hsv, vpLeaf, dock_zone::bottom);

            auto& frameGraph = m_renderer->get_frame_graph();

            m_graph = frameGraph.instantiate(m_graphTemplate, "main");
            m_app.set_output(m_graph, ui_layout_view::OutLayoutImage);

            return true;
        }

        void run()
        {
            time lastTime = clock::now();

            while (m_app.process_events())
            {
                const time now = clock::now();
                const time dt = now - lastTime;
                lastTime = now;

                if (!m_app.acquire_images())
                {
                    continue;
                }

                build_frame(to_f32_seconds(dt));

                m_app.present();
                m_inputQueue.clear();

                ++m_frameIndex;
            }
        }

        void shutdown()
        {
            if (m_renderer && m_graph)
            {
                m_renderer->get_frame_graph().remove(m_graph);
            }

            m_atlasCache.clear();
            m_ui.shutdown();
            m_app.shutdown();
        }

    private:
        void build_frame(f32 dt)
        {
            update_frame_stats(dt);

            const auto windowSize = m_app.get_main_window().get_size();
            const vec2u resolution{max(windowSize.x, 1u), max(windowSize.y, 1u)};

            const vec2 size{f32(resolution.x), f32(resolution.y)};
            const auto& events = m_inputQueue.get_events();

            m_ui.begin_frame({events.data(), events.size()}, time::from_seconds(dt), size);

            {
                auto root = panel(m_ui,
                    {rootId},
                    panel_style{
                        .backgroundColor = {0.12f, 0.12f, 0.16f, 1.f},
                        .cornerRadius = 6.f,
                        .padding = {16.f, 16.f, 16.f, 16.f},
                        .direction = layout_direction::top_to_bottom,
                        .gap = 16.f,
                        .width = percent_size(1.f),
                        .height = percent_size(1.f),
                    });

                build_menu_bar();
                if (m_showDockingDemo)
                {
                    m_dockSpace.begin_dock_space(m_ui, {16.f, 58.f, max(size.x - 32.f, 0.f), max(size.y - 74.f, 0.f)});
                    for (const auto& vp : m_dockSpace.get_visible_panels())
                    {
                        build_docked_panel(vp.panelId, vp.contentRect);
                    }
                    m_dockSpace.end_dock_space(m_ui);
                }
                else
                {
                    build_header();
                    build_middle();
                    build_phase1_showcase();
                    build_footer();
                }
            }

            m_ui.end_frame();

            const span drawCommands = m_ui.get_draw_commands();
            const span textures = m_ui.get_textures();
            const span textureCommands = m_ui.get_texture_commands();

            auto& frameGraph = m_renderer->get_frame_graph();

            frameGraph.set_input(m_graph, ui_layout_view::InResolution, resolution).assert_value();
            frameGraph.set_input(m_graph, ui_layout_view::InDrawCommands, drawCommands).assert_value();
            frameGraph.set_input(m_graph, ui_layout_view::InTextures, textures).assert_value();
            frameGraph.set_input(m_graph, ui_layout_view::InTextureCommands, textureCommands).assert_value();
            frameGraph.set_input(m_graph, ui_layout_view::InAtlasCache, &m_atlasCache).assert_value();
        }

        void build_menu_bar()
        {
            m_ui.push_id("menu_bar");
            if (begin_menu_bar(m_ui, m_ui.make_id("bar")))
            {
                if (begin_menu(m_ui, m_ui.make_id("file"), "File"_hsv))
                {
                    if (menu_item(m_ui, m_ui.make_id("open_modal"), "About Sandbox..."_hsv, "Ctrl+I"_hsv))
                    {
                        open_popup(m_ui, m_ui.make_id("about_modal"));
                        close_popup(m_ui, m_ui.make_id("file"));
                    }
                    end_menu(m_ui);
                }

                if (begin_menu(m_ui, m_ui.make_id("view"), "View"_hsv))
                {
                    if (menu_item(m_ui,
                            m_ui.make_id("toggle_panel"),
                            "Show Animated Panel"_hsv,
                            {},
                            m_showAnimatedPanel))
                    {
                        m_showAnimatedPanel = !m_showAnimatedPanel;
                        close_popup(m_ui, m_ui.make_id("view"));
                    }
                    if (menu_item(m_ui, m_ui.make_id("toggle_dock"), "Docking Demo"_hsv, {}, m_showDockingDemo))
                    {
                        m_showDockingDemo = !m_showDockingDemo;
                        close_popup(m_ui, m_ui.make_id("view"));
                    }
                    end_menu(m_ui);
                }

                end_menu_bar(m_ui);
            }

            if (begin_popup(m_ui, m_ui.make_id("about_modal"), {}, true))
            {
                label(m_ui, m_ui.make_id("modal_title"), "oblo::ui Sandbox"_hsv);
                label(m_ui, m_ui.make_id("modal_desc"), "Press Escape or Close to dismiss."_hsv);
                if (button(m_ui, m_ui.make_id("modal_close"), "Close"_hsv))
                {
                    close_popup(m_ui, m_ui.make_id("about_modal"));
                }
                end_popup(m_ui);
            }

            m_ui.pop_id();
        }

        void build_docked_panel(layout_id panelId, rect contentRect)
        {
            m_ui.push_id(panelId.value);
            container_scope body = container_builder{}
                                       .id(m_ui.make_id("body"))
                                       .direction(layout_direction::top_to_bottom)
                                       .width(fixed_size(contentRect.width))
                                       .height(fixed_size(contentRect.height))
                                       .padding({8.f, 8.f, 8.f, 8.f})
                                       .clip_children(true)
                                       .floating({
                                           .anchorId = {},
                                           .anchorPoint = alignment::top_left(),
                                           .selfPoint = alignment::top_left(),
                                           .offset = {contentRect.x, contentRect.y},
                                           .layer = draw_layer::docked,
                                           .ignoreParentClip = true,
                                       })
                                       .build(m_ui.get_layout());

            if (panelId == layout_id{9001}) // Viewport
            {
                const text_span spans[] = {
                    {.text = "3D Viewport ", .color = {0.95f, 0.96f, 1.f, 1.f}},
                    {.text = "(Drag tabs to split/merge)", .color = {0.55f, 0.75f, 0.95f, 1.f}},
                };
                rich_label(m_ui, m_ui.make_id("vp_lbl"), spans);
            }
            else if (panelId == layout_id{9002}) // Hierarchy
            {
                if (tree_node(m_ui, m_ui.make_id("scene"), "Scene Root"_hsv))
                {
                    tree_node(m_ui, m_ui.make_id("cam"), "Main Camera"_hsv, {.leaf = true});
                    tree_node(m_ui, m_ui.make_id("sun"), "Directional Light"_hsv, {.leaf = true});
                    tree_node(m_ui, m_ui.make_id("mesh"), "Sponza Mesh"_hsv, {.leaf = true, .selected = true});
                    tree_pop(m_ui);
                }
            }
            else if (panelId == layout_id{9003}) // Inspector
            {
                if (begin_table(m_ui, m_ui.make_id("props"), 2))
                {
                    table_setup_column(m_ui, 0, "Property"_hsv, 1.f);
                    table_setup_column(m_ui, 1, "Value"_hsv, 1.f);
                    table_headers_row(m_ui);

                    table_next_row(m_ui);
                    table_set_column_index(m_ui, 0);
                    label(m_ui, m_ui.make_id("p0"), "Speed"_hsv);
                    table_set_column_index(m_ui, 1);
                    drag_float(m_ui, m_ui.make_id("v0"), m_dockDemoSpeed, 0.1f, 0.f, 100.f);

                    table_next_row(m_ui);
                    table_set_column_index(m_ui, 0);
                    label(m_ui, m_ui.make_id("p1"), "Albedo"_hsv);
                    table_set_column_index(m_ui, 1);
                    color_edit3(m_ui, m_ui.make_id("v1"), m_dockDemoColor);

                    end_table(m_ui);
                }
            }
            else if (panelId == layout_id{9004}) // Console
            {
                auto s = scroll_area(m_ui, m_ui.make_id("log_scroll"), {.height = percent_size(1.f)});
                for (u32 i = 0; i < 12; ++i)
                {
                    const text_span logSpans[] = {
                        {.text = "[INFO] ", .color = {0.42f, 0.88f, 0.56f, 1.f}},
                        {.text = "Frame graph compiled cleanly.", .color = {0.88f, 0.90f, 0.94f, 1.f}},
                    };
                    rich_label(m_ui, m_ui.make_id(i), logSpans);
                }
            }

            m_ui.pop_id();
        }

        void build_header()
        {
            auto header = panel(m_ui,
                {headerId},
                panel_style{
                    .padding = {8.f, 8.f, 8.f, 8.f},
                    .direction = layout_direction::left_to_right,
                    .gap = 8.f,
                    .width = percent_size(1.f),
                    .height = fit_size(),
                    .alignment = alignment::center_left(),
                });

            string_builder name;

            for (u32 i = 0; i < numHeaderButtons; ++i)
            {
                name.clear().format("Button #{}", i);
                button(m_ui, {firstButtonId + i}, name.as<hashed_string_view>());
            }

            checkbox(m_ui, {showPanelId}, m_showAnimatedPanel, "Show panel"_hsv);
            checkbox(m_ui, {expandPanelId}, m_expandedAnimatedPanel, "Expand"_hsv);
        }

        void build_phase1_showcase()
        {
            m_ui.push_id("phase1_showcase");

            auto p = panel(m_ui,
                m_ui.make_id("panel"),
                panel_style{
                    .backgroundColor = {0.10f, 0.11f, 0.15f, 1.f},
                    .cornerRadius = 6.f,
                    .padding = {12.f, 12.f, 8.f, 8.f},
                    .direction = layout_direction::left_to_right,
                    .gap = 16.f,
                    .width = percent_size(1.f),
                    .height = fit_size(),
                    .alignment = alignment::center_left(),
                });

            const text_span spans[] = {
                {.text = "Phase 1: ", .color = {0.92f, 0.94f, 0.98f, 1.f}},
                {.text = "Rich ", .color = {0.35f, 0.78f, 0.98f, 1.f}},
                {.text = "Text ", .color = {0.42f, 0.88f, 0.56f, 1.f}},
                {.text = "Spans", .color = {0.98f, 0.72f, 0.30f, 1.f}},
            };
            rich_label(m_ui, m_ui.make_id("rich"), spans);

            const layout_id canvasId = m_ui.make_id("canvas");
            {
                container_scope canvas = container_builder{}
                                             .id(canvasId)
                                             .width(fixed_size(220.f))
                                             .height(fixed_size(44.f))
                                             .background_color({0.07f, 0.08f, 0.11f, 1.f})
                                             .corner_radius(6.f)
                                             .border_color({0.35f, 0.65f, 0.95f, 1.f})
                                             .border_width(2.f)
                                             .clip_children(true)
                                             .build(m_ui.get_layout());
            }

            rect canvasRect{};
            if (m_ui.get_last_frame_rect(canvasId, canvasRect))
            {
                const vec2 o{canvasRect.x, canvasRect.y};
                m_ui.draw_line(o + vec2{12.f, 32.f},
                    o + vec2{68.f, 12.f},
                    {0.95f, 0.35f, 0.35f, 1.f},
                    2.5f,
                    &canvasRect);
                m_ui.draw_cubic_bezier(o + vec2{76.f, 34.f},
                    o + vec2{106.f, 4.f},
                    o + vec2{126.f, 40.f},
                    o + vec2{156.f, 10.f},
                    {0.35f, 0.85f, 0.55f, 1.f},
                    2.5f,
                    &canvasRect);
                m_ui.draw_triangle(o + vec2{176.f, 34.f},
                    o + vec2{192.f, 10.f},
                    o + vec2{208.f, 34.f},
                    {0.98f, 0.75f, 0.28f, 1.f},
                    &canvasRect);
            }

            m_ui.pop_id();
        }

        void build_middle()
        {
            const bool horizontal = m_middleDirection == dirHorizontalId;

            auto middle = panel(m_ui,
                {middleId},
                panel_style{
                    .padding = {8.f, 8.f, 8.f, 8.f},
                    .direction = horizontal ? layout_direction::left_to_right : layout_direction::top_to_bottom,
                    .gap = 16.f,
                    .width = percent_size(1.f),
                    .height = horizontal ? percent_size(0.65f) : fit_size(),
                });

            {
                auto sidebar = panel(m_ui,
                    {firstSidebarItemId - 1},
                    panel_style{
                        .direction = layout_direction::top_to_bottom,
                        .gap = 8.f,
                        .width = horizontal ? percent_size(0.25f) : percent_size(1.f),
                        .height = horizontal ? percent_size(1.f) : fit_size(),
                    });

                string_builder name;

                for (u32 i = 0; i < array_size(m_sidebarChecked); ++i)
                {
                    name.clear().format("Item #{}", i);
                    checkbox(m_ui, {firstSidebarItemId + i}, m_sidebarChecked[i], name.as<hashed_string_view>());
                }

                {
                    auto combo = ui::combo_box_builder{m_ui,
                        {comboEasingId},
                        easing_names[u32(m_selectedEasing)],
                        ui::combo_style{.width = fixed_size(200.f)}};

                    const ui::context::id_scope easingScope{m_ui, "easing_items"};
                    for (u32 i = 0; i < array_size(easing_names); ++i)
                    {
                        if (combo.add_item(m_ui.make_id(i), easing_names[i]))
                        {
                            m_selectedEasing = easing_function(i);
                        }
                    }
                }

                {
                    auto directionGroup = ui::radio_group_builder{m_ui, m_middleDirection};

                    directionGroup.add_option(dirVerticalId, "Vertical");
                    directionGroup.add_option(dirHorizontalId, "Horizontal");
                }

                label(m_ui, {sliderCornerLabelId}, "Corner radius"_hsv);
                slider(m_ui, {sliderCornerId}, m_panelCornerRadius, ui::slider_style{}, 0.f, 40.f);
            }

            if (m_showAnimatedPanel)
            {
                const sizing panelWidth = horizontal
                    ? (m_expandedAnimatedPanel ? percent_size(0.6f) : percent_size(0.3f))
                    : percent_size(1.f);
                const sizing panelHeight = horizontal
                    ? (m_expandedAnimatedPanel ? percent_size(0.9f) : percent_size(0.5f))
                    : fixed_size(m_expandedAnimatedPanel ? 220.f : 120.f);

                auto animatedPanel = panel(m_ui,
                    {animatedPanelId},
                    panel_style{
                        .backgroundColor = {0.08f, 0.08f, 0.10f, 1.f},
                        .cornerRadius = m_panelCornerRadius,
                        .padding = {16.f, 16.f, 16.f, 16.f},
                        .direction = layout_direction::top_to_bottom,
                        .gap = 8.f,
                        .width = panelWidth,
                        .height = panelHeight,
                        .animation = make_fade_scale_animation(time::from_seconds(1.f), m_selectedEasing),
                    });

                label(m_ui, {animatedLabelId}, m_expandedAnimatedPanel ? "Expanded panel"_hsv : "Animated panel"_hsv);
            }
        }

        void build_footer()
        {
            auto footer = panel(m_ui,
                {footerId},
                panel_style{
                    .padding = {8.f, 8.f, 8.f, 8.f},
                    .direction = layout_direction::left_to_right,
                    .gap = 8.f,
                    .width = percent_size(1.f),
                    .height = fit_size(),
                });

            button(m_ui, {applyId}, "Apply"_hsv);

            const bool close = button(m_ui, {closeId}, "Close"_hsv);

            if (close)
            {
                m_app.get_main_window().destroy();
            }

            const f32 fps = m_avgFrameTime > 0.f ? 1.f / m_avgFrameTime : 0.f;
            m_statusBuilder.clear().format("{} fps | {:.1f} ms", u32(fps + 0.5f), m_avgFrameTime * 1000.f);
            label(m_ui, {statusId}, m_statusBuilder.as<hashed_string_view>());
        }

        void update_frame_stats(f32 dt)
        {
            // Exponential moving average keeps the readout stable instead of jittering
            // frame-to-frame.
            m_avgFrameTime += (dt - m_avgFrameTime) * 0.1f;
        }

    private:
        renderer* m_renderer{};

        frame_graph_registry m_nodeRegistry;
        frame_graph_template m_graphTemplate;

        graphics_app m_app;
        h32<frame_graph_subgraph> m_graph{};

        ui::context m_ui;
        ui::dock_space m_dockSpace;
        input_queue m_inputQueue;
        bool m_showDockingDemo{false};
        f32 m_dockDemoSpeed{12.5f};
        f32 m_dockDemoColor[3]{0.35f, 0.65f, 0.95f};

        ui_atlas_cache m_atlasCache;

        bool m_sidebarChecked[3]{};

        bool m_showAnimatedPanel{};
        bool m_expandedAnimatedPanel{};

        easing_function m_selectedEasing = easing_function::ease_out_bounce;
        layout_id m_middleDirection{dirVerticalId};
        f32 m_panelCornerRadius{12.f};

        f32 m_avgFrameTime{1.f / 60.f};
        string_builder m_statusBuilder;

        u32 m_frameIndex{};
    };
}

int main()
{
    if (!oblo::platform::init())
    {
        return 1;
    }

    const auto platformShutdown = oblo::finally([] { oblo::platform::shutdown(); });

    oblo::module_manager moduleManager;

    auto& mm = oblo::module_manager::get();

    auto* const logModule = mm.load<oblo::log::log_module>();
    OBLO_ASSERT(logModule);

    logModule->add_sink(oblo::allocate_unique<oblo::log::file_sink>(stderr));

    auto* const vkEngine = mm.load<oblo::vk::vulkan_engine_module>();
    OBLO_ASSERT(vkEngine);

    if (!mm.finalize())
    {
        oblo::log::error("Failed to initialize the UI Layout sandbox engine");
        return 1;
    }

    oblo::ui::ui_layout_sandbox sandbox;

    if (!sandbox.init(*vkEngine))
    {
        return 1;
    }

    sandbox.run();
    sandbox.shutdown();

    return 0;
}
