#include <oblo/editor/ui/oblo_ui_host.hpp>

#include <oblo/app/imgui_texture.hpp>
#include <oblo/renderer/graph/frame_graph.hpp>
#include <oblo/renderer/graph/frame_graph_registry.hpp>
#include <oblo/ui/renderer/ui_layout_graph.hpp>
#include <oblo/ui/renderer/ui_layout_render_node.hpp>

#include <imgui.h>

namespace oblo::editor
{
    bool oblo_ui_host::init(frame_graph& fg)
    {
        if (m_initialized)
        {
            return true;
        }

        if (!m_ui.init())
        {
            return false;
        }

        frame_graph_registry registry;
        registry.register_node<ui_layout_render_node>();
        m_graphTemplate = ui_layout_view::create(registry);
        m_subgraph = fg.instantiate(m_graphTemplate);
        m_initialized = true;
        return true;
    }

    void oblo_ui_host::shutdown(frame_graph& fg)
    {
        if (!m_initialized)
        {
            return;
        }

        if (m_subgraph)
        {
            fg.remove(m_subgraph);
            m_subgraph = {};
        }

        m_atlasCache.clear();
        m_ui.shutdown();
        m_initialized = false;
    }

    bool oblo_ui_host::begin_frame(f32 dt)
    {
        if (!m_initialized)
        {
            return false;
        }

        const ImVec2 avail = ImGui::GetContentRegionAvail();
        if (avail.x < 1.f || avail.y < 1.f)
        {
            return false;
        }

        m_resolution = {u32(avail.x), u32(avail.y)};
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const ImGuiIO& io = ImGui::GetIO();

        m_events.clear();

        if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows))
        {
            const f32 mx = io.MousePos.x - origin.x;
            const f32 my = io.MousePos.y - origin.y;

            m_events.push_back({.kind = input_event_kind::mouse_move, .mouseMove = {mx, my}});

            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            {
                m_events.push_back({.kind = input_event_kind::mouse_press, .mousePress = {mouse_key::left, mx, my}});
            }
            if (ImGui::IsMouseReleased(ImGuiMouseButton_Left))
            {
                m_events.push_back({.kind = input_event_kind::mouse_release, .mouseRelease = {mouse_key::left, mx, my}});
            }
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Right))
            {
                m_events.push_back({.kind = input_event_kind::mouse_press, .mousePress = {mouse_key::right, mx, my}});
            }
            if (ImGui::IsMouseReleased(ImGuiMouseButton_Right))
            {
                m_events.push_back({.kind = input_event_kind::mouse_release, .mouseRelease = {mouse_key::right, mx, my}});
            }
            if (io.MouseWheel != 0.f || io.MouseWheelH != 0.f)
            {
                m_events.push_back({.kind = input_event_kind::mouse_wheel, .mouseWheel = {io.MouseWheelH, io.MouseWheel, mx, my}});
            }
        }

        if (ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows))
        {
            for (const ImWchar ch : io.InputQueueCharacters)
            {
                m_events.push_back({.kind = input_event_kind::text_input, .textInput = {u32(ch)}});
            }

            if (ImGui::IsKeyPressed(ImGuiKey_Escape))
            {
                m_events.push_back({.kind = input_event_kind::keyboard_press, .keyboardPress = {keyboard_key::escape}});
            }
            if (ImGui::IsKeyPressed(ImGuiKey_Backspace))
            {
                m_events.push_back({.kind = input_event_kind::keyboard_press, .keyboardPress = {keyboard_key::backspace}});
            }
            if (ImGui::IsKeyPressed(ImGuiKey_Enter))
            {
                m_events.push_back({.kind = input_event_kind::keyboard_press, .keyboardPress = {keyboard_key::enter}});
            }
        }

        m_ui.begin_frame({m_events.data(), m_events.size()},
            time::from_seconds(dt),
            {f32(m_resolution.x), f32(m_resolution.y)});
        return true;
    }

    void oblo_ui_host::end_frame(frame_graph& fg)
    {
        m_ui.end_frame();

        fg.set_input(m_subgraph, ui_layout_view::InResolution, m_resolution).assert_value();
        fg.set_input(m_subgraph, ui_layout_view::InDrawCommands, m_ui.get_draw_commands()).assert_value();
        fg.set_input(m_subgraph, ui_layout_view::InTextures, m_ui.get_textures()).assert_value();
        fg.set_input(m_subgraph, ui_layout_view::InTextureCommands, m_ui.get_texture_commands()).assert_value();
        fg.set_input(m_subgraph, ui_layout_view::InAtlasCache, &m_atlasCache).assert_value();

        const ImTextureID texId = oblo::imgui::add_image(m_subgraph, ui_layout_view::OutLayoutImage);
        ImGui::Image(texId, ImVec2{f32(m_resolution.x), f32(m_resolution.y)});
    }
}
