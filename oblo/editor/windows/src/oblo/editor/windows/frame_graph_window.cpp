#include <oblo/editor/windows/frame_graph_window.hpp>

#include <oblo/app/imgui_texture.hpp>
#include <oblo/core/deque.hpp>
#include <oblo/core/service_registry.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/editor/service_context.hpp>
#include <oblo/editor/ui/oblo_ui_host.hpp>
#include <oblo/editor/window_update_context.hpp>
#include <oblo/gpu/structs.hpp>
#include <oblo/renderer/graph/frame_graph.hpp>
#include <oblo/renderer/graph/frame_graph_resources_impl.hpp>
#include <oblo/renderer/graph/pins.hpp>

#include <imgui.h>

namespace oblo::editor
{
    struct frame_graph_window::impl
    {
        frame_graph* frameGraph{};
        oblo_ui_host uiHost;

        deque<h32<frame_graph_subgraph>> subgraphs;
        deque<frame_graph_output_desc> subgraphOutputs;

        h32<frame_graph_subgraph> selectedGraph{};
        u32 selectedOutputIndex{};

        type_id selectedOutputType{};
        string selectedOutputName;

        void draw_left_panel();
        void draw_right_panel();
    };

    frame_graph_window::frame_graph_window() = default;

    frame_graph_window::~frame_graph_window()
    {
        if (m_impl && m_impl->frameGraph)
        {
            m_impl->uiHost.shutdown(*m_impl->frameGraph);
        }
    }

    void frame_graph_window::init(const window_update_context& ctx)
    {
        m_impl = allocate_unique<impl>();
        m_impl->frameGraph = ctx.services.find<frame_graph>();
        OBLO_ASSERT(m_impl->frameGraph);
        if (m_impl->frameGraph)
        {
            m_impl->uiHost.init(*m_impl->frameGraph);
        }
    }

    bool frame_graph_window::update(const window_update_context&)
    {
        bool isOpen = true;

        if (ImGui::Begin("Frame Graph Debug", &isOpen))
        {
            m_impl->draw_left_panel();
            ImGui::SameLine();
            m_impl->draw_right_panel();
        }

        ImGui::End();

        return isOpen;
    }

    void frame_graph_window::impl::draw_left_panel()
    {
        if (!ImGui::BeginChild("#left_panel", ImVec2{300, 0}, ImGuiChildFlags_ResizeX, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse))
        {
            ImGui::EndChild();
            return;
        }

        if (frameGraph && uiHost.begin_frame(ImGui::GetIO().DeltaTime))
        {
            namespace ui = ::oblo::ui;
            ui::context& u = uiHost.ui();

            {
                auto scroll = ui::scroll_area(u,
                    u.make_id("fg_tree"),
                    {.width = ui::percent_size(1.f), .height = ui::percent_size(1.f)});

                subgraphs.clear();
                frameGraph->fetch_subgraphs(subgraphs);

                string_builder builder;

                for (auto& sg : subgraphs)
                {
                    u.push_id(sg.value);
                    const ui::layout_id sgId = u.make_id("sg");

                    builder.clear().format("Subgraph #{}", sg.value);
                    if (ui::tree_node(u, sgId, builder.as<hashed_string_view>()))
                    {
                        subgraphOutputs.clear();
                        frameGraph->fetch_outputs(sg, subgraphOutputs);

                        for (u32 outputIndex = 0; outputIndex < subgraphOutputs.size32(); ++outputIndex)
                        {
                            const bool isSelected = selectedGraph == sg && selectedOutputIndex == outputIndex;
                            const auto& output = subgraphOutputs[outputIndex];

                            builder = output.name;
                            if (ui::selectable(u, u.make_id(outputIndex), builder.as<hashed_string_view>(), isSelected))
                            {
                                selectedGraph = sg;
                                selectedOutputIndex = outputIndex;
                                selectedOutputName = output.name;
                                selectedOutputType = output.type;
                            }
                        }

                        ui::tree_pop(u);
                    }

                    u.pop_id();
                }
            }

            uiHost.end_frame(*frameGraph);
        }

        ImGui::EndChild();
    }

    void frame_graph_window::impl::draw_right_panel()
    {
        if (!ImGui::BeginChild("#right_panel", ImVec2{0, 0}, 0, ImGuiWindowFlags_HorizontalScrollbar))
        {
            ImGui::EndChild();
            return;
        }

        if (selectedOutputType == get_type_id<frame_graph_texture_impl>())
        {
            const auto imageId = imgui::add_image(selectedGraph, selectedOutputName);

            ImVec2 imageSize{};

            if (auto t = frameGraph->get_output<frame_graph_texture_impl>(selectedGraph, selectedOutputName))
            {
                const gpu::image_descriptor& descriptor = (*t)->descriptor;
                imageSize = {f32(descriptor.width), f32(descriptor.height)};
            }

            if (imageSize.x == 0 || imageSize.y == 0)
            {
                imageSize = ImGui::GetContentRegionAvail();
            }

            ImGui::Image(imageId, imageSize);
        }

        ImGui::EndChild();
    }
}