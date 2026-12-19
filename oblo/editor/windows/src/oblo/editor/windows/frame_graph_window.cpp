#include <oblo/editor/windows/frame_graph_window.hpp>

#include <oblo/core/deque.hpp>
#include <oblo/core/service_registry.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/editor/service_context.hpp>
#include <oblo/editor/ui/ui_shell.hpp>
#include <oblo/editor/window_update_context.hpp>
#include <oblo/gpu/structs.hpp>
#include <oblo/renderer/graph/frame_graph.hpp>
#include <oblo/renderer/graph/frame_graph_resources_impl.hpp>
#include <oblo/renderer/graph/pins.hpp>

namespace oblo::editor
{
    struct frame_graph_window::impl
    {
        frame_graph* frameGraph{};
        ui_shell* shell{};

        deque<h32<frame_graph_subgraph>> subgraphs;
        deque<frame_graph_output_desc> subgraphOutputs;

        h32<frame_graph_subgraph> selectedGraph{};
        u32 selectedOutputIndex{};

        type_id selectedOutputType{};
        string selectedOutputName;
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
            const ui::rect panelRect = m_impl->shell->current_panel_rect();

            auto root = ui::container_builder{}
                            .direction(ui::layout_direction::left_to_right)
                            .width(ui::percent_size(1.f))
                            .height(ui::percent_size(1.f))
                            .gap(4.f)
                            .build(u.get_layout());

            {
                auto scroll = ui::scroll_area(u,
                    u.make_id("fg_tree"),
                    {.width = ui::fixed_size(280.f), .height = ui::percent_size(1.f)});

                m_impl->subgraphs.clear();

                m_impl->frameGraph->fetch_subgraphs(m_impl->subgraphs);

                string_builder builder;

                for (h32 sg : m_impl->subgraphs)
                {
                    u.push_id(sg.value);
                    const ui::layout_id sgId = u.make_id("sg");

                    m_impl->frameGraph->fetch_name(sg, builder.clear()).assert_value();

                    if (builder.empty())
                    {
                        builder.format("Subgraph #{}", sg.value);
                    }

                    if (ui::tree_node(u, sgId, builder.as<hashed_string_view>()))
                    {
                        m_impl->subgraphOutputs.clear();
                        m_impl->frameGraph->fetch_outputs(sg, m_impl->subgraphOutputs).assert_value();

                        for (u32 outputIndex = 0; outputIndex < m_impl->subgraphOutputs.size32(); ++outputIndex)
                        {
                            const bool isSelected =
                                m_impl->selectedGraph == sg && m_impl->selectedOutputIndex == outputIndex;
                            const auto& output = m_impl->subgraphOutputs[outputIndex];

                            builder = output.name;
                            if (ui::selectable(u, u.make_id(outputIndex), builder.as<hashed_string_view>(), isSelected))
                            {
                                m_impl->selectedGraph = sg;
                                m_impl->selectedOutputIndex = outputIndex;
                                m_impl->selectedOutputName = output.name;
                                m_impl->selectedOutputType = output.type;
                            }
                        }

                        ui::tree_pop(u);
                    }

                    u.pop_id();
                }
            }

            const ui::layout_id previewId = u.make_id("fg_preview");
            {
                auto preview = ui::container_builder{}
                                   .id(previewId)
                                   .width(ui::fill_size())
                                   .height(ui::percent_size(1.f))
                                   .background_color(u.get_theme().panelBg)
                                   .build(u.get_layout());
            }

            if (m_impl->selectedOutputType == get_type_id<frame_graph_texture_impl>())
            {
                ui::rect previewRect{};
                if (u.get_last_frame_rect(previewId, previewRect) && previewRect.width > 1.f &&
                    previewRect.height > 1.f)
                {
                    const auto texId = m_impl->shell->add_external_image(*m_impl->frameGraph,
                        m_impl->selectedGraph,
                        m_impl->selectedOutputName);

                    ui::draw_command imgCmd{};
                    imgCmd.kind = ui::draw_command_kind::textured_rect;
                    imgCmd.fill = {1.f, 1.f, 1.f, 1.f};
                    imgCmd.texturedRect = {
                        .bounds = previewRect,
                        .uvRect = {0.f, 0.f, 1.f, 1.f},
                        .texture = texId,
                    };
                    u.add_draw_command(imgCmd, &panelRect);
                }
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
