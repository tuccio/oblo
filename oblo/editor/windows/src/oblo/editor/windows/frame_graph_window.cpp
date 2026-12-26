#include <oblo/editor/windows/frame_graph_window.hpp>

#include <IconsFontAwesome6.h>

#include <oblo/core/array_size.hpp>
#include <oblo/core/deque.hpp>
#include <oblo/core/service_registry.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/core/unique_ptr.hpp>
#include <oblo/editor/service_context.hpp>
#include <oblo/editor/ui/image_canvas.hpp>
#include <oblo/editor/ui/ui_shell.hpp>
#include <oblo/editor/window_update_context.hpp>
#include <oblo/gpu/structs.hpp>
#include <oblo/renderer/graph/frame_graph.hpp>
#include <oblo/renderer/graph/frame_graph_resources_impl.hpp>
#include <oblo/renderer/graph/pins.hpp>
#include <oblo/ui/docking.hpp>

namespace oblo::editor
{
    namespace
    {
        struct open_output_tab
        {
            h32<frame_graph_subgraph> graph{};
            string subgraphName;
            string outputName;
            string title;
            ui::layout_id panelId{};
            image_canvas_state canvas{};
            bool isPreview{};
        };

        ui::layout_id make_output_panel_id(h32<frame_graph_subgraph> sg, string_view outputName)
        {
            string_builder buf;
            buf.format("fg_out_{}_{}", sg.value, hash<string_view>{}(outputName));
            return ui::layout_id{u32(buf.as<hashed_string_view>().hash())};
        }
    }

    struct frame_graph_window::impl
    {
        frame_graph* frameGraph{};
        ui_shell* shell{};

        ui::dock_space dockSpace;
        deque<unique_ptr<open_output_tab>> openTabs;

        deque<h32<frame_graph_subgraph>> subgraphs;
        deque<frame_graph_output_desc> subgraphOutputs;

        bool sidebarOpen{true};
        bool focusFilter{true};
        bool focused{};
        char filterBuf[256]{};
        u32 filterLen{};

        open_output_tab* find_tab(ui::layout_id panelId) const
        {
            for (const auto& tab : openTabs)
            {
                if (tab && tab->panelId == panelId)
                {
                    return tab.get();
                }
            }
            return nullptr;
        }

        open_output_tab* find_tab(h32<frame_graph_subgraph> sg, string_view outputName) const
        {
            for (const auto& tab : openTabs)
            {
                if (tab && tab->graph == sg && tab->outputName == outputName)
                {
                    return tab.get();
                }
            }
            return nullptr;
        }

        open_output_tab* find_preview_tab() const
        {
            for (const auto& tab : openTabs)
            {
                if (tab && tab->isPreview)
                {
                    return tab.get();
                }
            }
            return nullptr;
        }

        void open_or_focus_tab(h32<frame_graph_subgraph> sg,
            const string& sgName,
            string_view outputName,
            bool pinTab)
        {
            string_builder builder;

            if (open_output_tab* existing = find_tab(sg, outputName))
            {
                if (pinTab && existing->isPreview)
                {
                    existing->isPreview = false;
                }
                dockSpace.focus_panel(existing->panelId);
                return;
            }

            if (!pinTab)
            {
                if (open_output_tab* preview = find_preview_tab())
                {
                    preview->graph = sg;
                    preview->subgraphName = sgName;
                    preview->outputName = string{outputName};
                    builder.format("{}: {}", sgName, outputName);
                    preview->title = string{builder.view()};
                    preview->canvas.reset();
                    dockSpace.set_panel_info(preview->panelId, hashed_string_view{preview->title}, true);
                    dockSpace.focus_panel(preview->panelId);
                    return;
                }
            }

            auto tab = allocate_unique<open_output_tab>();
            tab->graph = sg;
            tab->subgraphName = sgName;
            tab->outputName = string{outputName};
            builder.format("{}: {}", sgName, outputName);
            tab->title = string{builder.view()};
            tab->panelId = make_output_panel_id(sg, outputName);
            tab->isPreview = !pinTab;

            dockSpace.add_panel(tab->panelId,
                hashed_string_view{tab->title},
                dockSpace.root(),
                ui::dock_zone::center,
                true);

            openTabs.push_back(std::move(tab));
        }

        void prune_closed_tabs()
        {
            for (usize i = openTabs.size(); i-- > 0;)
            {
                const auto& tab = openTabs[i];
                if (!tab || (!dockSpace.find_panel_leaf(tab->panelId) && !dockSpace.is_floating(tab->panelId)))
                {
                    openTabs.erase(openTabs.begin() + i);
                }
            }
        }
    };

    frame_graph_window::frame_graph_window() = default;
    frame_graph_window::~frame_graph_window() = default;

    void frame_graph_window::init(const window_update_context& ctx)
    {
        m_impl = allocate_unique<impl>();
        m_impl->frameGraph = ctx.services.find<frame_graph>();
        m_impl->shell = ctx.services.find<ui_shell>();
        OBLO_ASSERT(m_impl->frameGraph);
    }

    bool frame_graph_window::update(const window_update_context&)
    {
        bool isOpen = true;
        if (!m_impl->shell || !m_impl->frameGraph)
        {
            return isOpen;
        }

        if (m_impl->shell->begin_panel("frame_graph"_hsv, "Frame Graph Debug", &isOpen, ui::dock_zone::none))
        {
            ui::context& u = m_impl->shell->ui();
            const ui::theme& t = u.get_theme();
            const ui::rect panelRect = m_impl->shell->current_panel_rect();

            if (u.mouse_clicked_this_frame(mouse_key::left) || u.mouse_clicked_this_frame(mouse_key::right))
            {
                m_impl->focused = panelRect.contains(u.mouse_position());
            }

            if ((m_impl->focused || panelRect.contains(u.mouse_position())) && u.primary_mod_down() &&
                u.key_pressed_this_frame(keyboard_key::f))
            {
                m_impl->sidebarOpen = true;
                m_impl->focusFilter = true;
            }

            auto root = ui::container_builder{}
                            .direction(ui::layout_direction::left_to_right)
                            .width(ui::percent_size(1.f))
                            .height(ui::percent_size(1.f))
                            .gap(4.f)
                            .build(u.get_layout());

            // Left collapsible tray
            if (m_impl->sidebarOpen)
            {
                constexpr f32 sidebarWidth = 280.f;
                constexpr f32 collapseBtnWidth = 28.f;
                constexpr f32 headerGap = 4.f;

                auto sidebar = ui::container_builder{}
                                   .direction(ui::layout_direction::top_to_bottom)
                                   .width(ui::fixed_size(sidebarWidth))
                                   .height(ui::percent_size(1.f))
                                   .gap(4.f)
                                   .clip_children(true)
                                   .build(u.get_layout());

                {
                    auto header = ui::container_builder{}
                                      .direction(ui::layout_direction::left_to_right)
                                      .width(ui::percent_size(1.f))
                                      .height(ui::fit_size())
                                      .gap(headerGap)
                                      .align_y(ui::alignment_y::center)
                                      .build(u.get_layout());

                    const ui::layout_id filterId = u.make_id("fg_filter");
                    if (m_impl->focusFilter)
                    {
                        u.focus_text_input(filterId, true);
                        m_impl->focusFilter = false;
                    }

                    ui::filter_input(u,
                        filterId,
                        m_impl->filterBuf,
                        m_impl->filterLen,
                        array_size32(m_impl->filterBuf) - 1,
                        "Filter subgraphs / outputs..."_hsv,
                        {.width = ui::fixed_size(sidebarWidth - collapseBtnWidth - headerGap)});

                    if (ui::button(u,
                            u.make_id("fg_collapse"),
                            hashed_string_view{ICON_FA_ANGLES_LEFT},
                            {.width = ui::fixed_size(collapseBtnWidth)}))
                    {
                        m_impl->sidebarOpen = false;
                    }
                }

                {
                    auto scroll = ui::scroll_area(u,
                        u.make_id("fg_tree"),
                        {.width = ui::percent_size(1.f), .height = ui::fill_size()});

                    m_impl->subgraphs.clear();
                    m_impl->frameGraph->fetch_subgraphs(m_impl->subgraphs);

                    const string_view filterView{m_impl->filterBuf, m_impl->filterLen};
                    const bool isFiltering = !filterView.empty();
                    const type_id texType = get_type_id<frame_graph_texture_impl>();

                    string_builder builder;

                    for (h32 sg : m_impl->subgraphs)
                    {
                        const ui::id_scope sgIdScope{u, sg.value};
                        const ui::layout_id sgId = u.make_id("sg");

                        m_impl->frameGraph->fetch_name(sg, builder.clear()).assert_value();
                        if (builder.empty())
                        {
                            builder.format("Subgraph #{}", sg.value);
                        }
                        const string sgName{builder.view()};

                        // Skip ephemeral/sink subgraphs
                        if (sgName == "Swapchain" || sgName == "Push image")
                        {
                            continue;
                        }

                        m_impl->subgraphOutputs.clear();
                        m_impl->frameGraph->fetch_outputs(sg, m_impl->subgraphOutputs).assert_value();

                        const bool sgMatches = !isFiltering || contains_icase(sgName, filterView);
                        bool anyOutputMatches = false;
                        if (isFiltering && !sgMatches)
                        {
                            for (const auto& output : m_impl->subgraphOutputs)
                            {
                                if (output.type == texType && contains_icase(output.name, filterView))
                                {
                                    anyOutputMatches = true;
                                    break;
                                }
                            }
                        }

                        if (!sgMatches && !anyOutputMatches)
                        {
                            continue;
                        }

                        if (ui::tree_node(u, sgId, hashed_string_view{sgName}, {.defaultOpen = isFiltering}))
                        {
                            for (u32 outputIndex = 0; outputIndex < m_impl->subgraphOutputs.size32(); ++outputIndex)
                            {
                                const auto& output = m_impl->subgraphOutputs[outputIndex];
                                if (output.type != texType)
                                {
                                    continue;
                                }

                                if (isFiltering && !sgMatches && !contains_icase(output.name, filterView))
                                {
                                    continue;
                                }

                                open_output_tab* existing = m_impl->find_tab(sg, output.name);
                                const ui::layout_id itemId = u.make_id(outputIndex);
                                builder = output.name;

                                const bool clicked =
                                    ui::selectable(u, itemId, builder.as<hashed_string_view>(), existing != nullptr);
                                const bool doubleClicked = u.was_double_clicked(itemId);

                                if (doubleClicked || clicked)
                                {
                                    m_impl->open_or_focus_tab(sg, sgName, output.name, doubleClicked);
                                }
                            }

                            ui::tree_pop(u);
                        }
                    }
                }
            }
            else
            {
                auto collapsedStrip = ui::container_builder{}
                                          .direction(ui::layout_direction::top_to_bottom)
                                          .width(ui::fit_size())
                                          .height(ui::percent_size(1.f))
                                          .padding({2.f, 2.f, 2.f, 2.f})
                                          .build(u.get_layout());

                if (ui::button(u, u.make_id("fg_expand"), hashed_string_view{ICON_FA_ANGLES_RIGHT}))
                {
                    m_impl->sidebarOpen = true;
                }
            }

            // Right embedded dock space for frame graph output tabs
            const ui::layout_id dockAreaId = u.make_id("fg_dock_area");
            {
                auto dockArea = ui::container_builder{}
                                    .id(dockAreaId)
                                    .width(ui::fill_size())
                                    .height(ui::percent_size(1.f))
                                    .background_color(t.windowBg)
                                    .clip_children(true)
                                    .build(u.get_layout());
            }

            ui::rect dockRect{};
            if (u.get_last_frame_rect(dockAreaId, dockRect) && dockRect.width > 1.f && dockRect.height > 1.f)
            {
                const ui::id_scope dockScope{u, "fg_dock"};
                m_impl->dockSpace.begin_dock_space(u, dockRect);

                for (const auto& vis : m_impl->dockSpace.get_visible_panels())
                {
                    open_output_tab* tab = m_impl->find_tab(vis.panelId);
                    if (!tab)
                    {
                        continue;
                    }

                    const ui::id_scope tabBodyScope{u, tab->panelId.value};
                    const ui::container_descriptor desc{
                        .elementId = u.make_id("panel_body"_hsv),
                        .direction = ui::layout_direction::top_to_bottom,
                        .width = ui::fixed_size(max(vis.contentRect.width, 1.f)),
                        .height = ui::fixed_size(max(vis.contentRect.height, 1.f)),
                        .backgroundColor = t.panelBg,
                        .floating =
                            {
                                .anchorPoint = ui::alignment::top_left(),
                                .selfPoint = ui::alignment::top_left(),
                                .offset = {vis.contentRect.x, vis.contentRect.y},
                                .layer = vis.zOrder.layer,
                                .layerGroup = vis.zOrder.group,
                                .localOffset = vis.zOrder.local,
                                .ignoreParentClip = true,
                                .anchorToViewport = true,
                            },
                        .isFloating = true,
                        .clipChildren = true,
                    };

                    ui::begin_container(u.get_layout(), desc);

                    vec2 imageSize{};
                    bool hasTexture = false;
                    if (const auto texOut =
                            m_impl->frameGraph->get_output<frame_graph_texture_impl>(tab->graph, tab->outputName);
                        texOut && *texOut)
                    {
                        const auto& d = (*texOut)->descriptor;
                        imageSize = {f32(d.width), f32(d.height)};
                        hasTexture = true;
                    }

                    {
                        auto bar = ui::container_builder{}
                                       .direction(ui::layout_direction::left_to_right)
                                       .width(ui::percent_size(1.f))
                                       .height(ui::fit_size())
                                       .padding({6.f, 6.f, 4.f, 4.f})
                                       .gap(8.f)
                                       .align_y(ui::alignment_y::center)
                                       .build(u.get_layout());

                        string_builder info;
                        if (hasTexture)
                        {
                            info.format("{} / {}  ({:.0f}x{:.0f}, {:.0f}%)",
                                tab->subgraphName,
                                tab->outputName,
                                imageSize.x,
                                imageSize.y,
                                tab->canvas.zoom * 100.f);
                        }
                        else
                        {
                            info.format("{} / {}", tab->subgraphName, tab->outputName);
                        }

                        ui::label(u, {}, info.as<hashed_string_view>(), {.textColor = t.textDisabled});

                        if (ui::button(u, u.make_id("fg_reset_view"), "Reset View"_hsv))
                        {
                            tab->canvas.reset();
                        }
                    }

                    const ui::layout_id previewId = u.make_id("fg_preview");
                    {
                        auto preview = ui::container_builder{}
                                           .id(previewId)
                                           .width(ui::percent_size(1.f))
                                           .height(ui::fill_size())
                                           .background_color(t.panelBg)
                                           .clip_children(true)
                                           .build(u.get_layout());
                    }

                    if (hasTexture)
                    {
                        ui::rect previewRect{};
                        if (u.get_last_frame_rect(previewId, previewRect) && previewRect.width > 1.f &&
                            previewRect.height > 1.f)
                        {
                            const auto texId =
                                m_impl->shell->add_external_image(*m_impl->frameGraph, tab->graph, tab->outputName);
                            update_and_draw_image_canvas(u, previewId, previewRect, texId, imageSize, tab->canvas);
                        }
                    }

                    ui::end_container(u.get_layout());
                }

                m_impl->dockSpace.end_dock_space(u);
                m_impl->prune_closed_tabs();
            }

            m_impl->shell->end_panel();
        }

        if (!isOpen)
        {
            m_impl->shell->remove_panel("frame_graph"_hsv);
        }

        return isOpen;
    }
}
