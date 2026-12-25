#pragma once

#include <oblo/core/handle.hpp>
#include <oblo/core/unordered_map.hpp>
#include <oblo/editor/services/undo_stack.hpp>
#include <oblo/math/vec2.hpp>
#include <oblo/nodes/node_graph.hpp>
#include <oblo/ui/ui.hpp>

namespace oblo
{
    struct node_descriptor;
    // Generic, ImGui-free node graph canvas rendered via oblo::ui::context.
    // Designed to be shared between oblo's node_editor and external apps (e.g., tonebrix).
    class node_graph_canvas
    {
    public:
        void init(node_graph& graph);

        // Renders and interacts with the node graph inside `bounds` (logical UI coordinates).
        // Returns true if the graph structure was modified this frame.
        bool update(ui::context& ctx, ui::rect bounds);

        h32<node_graph_node> selected_node() const noexcept
        {
            return m_selectedNode;
        }

        void clear_selection() noexcept
        {
            m_selectedNode = {};
            m_multiSelected.clear();
        }

        vec2 pan() const noexcept
        {
            return m_pan;
        }

        f32 zoom() const noexcept
        {
            return m_zoom;
        }

        editor::undo_stack& undo_stack() noexcept
        {
            return m_undoStack;
        }

        const editor::undo_stack& undo_stack() const noexcept
        {
            return m_undoStack;
        }

    private:
        vec2 graph_to_screen(ui::rect bounds, vec2 p) const noexcept
        {
            return {bounds.x + p.x * m_zoom + m_pan.x, bounds.y + p.y * m_zoom + m_pan.y};
        }

        vec2 screen_to_graph(ui::rect bounds, vec2 p) const noexcept
        {
            return {(p.x - bounds.x - m_pan.x) / m_zoom, (p.y - bounds.y - m_pan.y) / m_zoom};
        }

    private:
        node_graph* m_graph{};
        vec2 m_pan{40.f, 40.f};
        f32 m_zoom{1.f};

        h32<node_graph_node> m_selectedNode{};
        dynamic_array<h32<node_graph_node>> m_multiSelected;
        h32<node_graph_node> m_draggingNode{};
        vec2 m_dragLastGraphPos{};
        dynamic_array<h32<node_graph_node>> m_dragNodes;
        dynamic_array<vec2> m_dragStartPositions;
        editor::undo_stack m_undoStack;
        unordered_map<h32<node_graph_node>, h32<node_graph_node>> m_nodeRemap;

        bool m_marqueeActive{false};
        vec2 m_marqueeStart{};

        h32<node_graph_out_pin> m_wiringFromOut{};
        h32<node_graph_in_pin> m_wiringFromIn{};
        h32<node_graph_out_pin> m_pendingWireOut{};
        h32<node_graph_in_pin> m_pendingWireIn{};

        bool m_panning{false};
        vec2 m_addPopupPos{};
        vec2 m_addPopupGraphPos{};
        char m_addSearchBuf[128]{};
        u32 m_addSearchLen{0};
        dynamic_array<const node_descriptor*> m_addNodeDescs;
        dynamic_array<h32<node_graph_node>> m_scratchNodes;
        dynamic_array<h32<node_graph_in_pin>> m_scratchInPins;
        dynamic_array<h32<node_graph_out_pin>> m_scratchOutPins;
        unordered_map<h32<node_graph_in_pin>, vec2> m_scratchInPinPos;
        unordered_map<h32<node_graph_out_pin>, vec2> m_scratchOutPinPos;
    };
}
