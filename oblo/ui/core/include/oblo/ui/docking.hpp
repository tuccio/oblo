#pragma once

#include <oblo/core/dynamic_array.hpp>
#include <oblo/core/string/hashed_string_view.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/core/unordered_map.hpp>
#include <oblo/ui/ui.hpp>

namespace oblo::ui
{
    constexpr u32 invalid_dock_node = ~u32{};

    enum class dock_split_axis : u8
    {
        horizontal, // childA = left, childB = right
        vertical,   // childA = top, childB = bottom
    };

    enum class dock_zone : u8
    {
        none,
        center,
        left,
        right,
        top,
        bottom,
    };

    struct dock_node
    {
        u32 parent{invalid_dock_node};
        u32 childA{invalid_dock_node};
        u32 childB{invalid_dock_node};
        dock_split_axis axis{dock_split_axis::horizontal};
        f32 splitRatio{0.5f};
        dynamic_array<layout_id> tabs;
        u32 activeTab{0};
        rect lastRect{};
        bool alive{true};

        bool is_leaf() const noexcept
        {
            return childA == invalid_dock_node && childB == invalid_dock_node;
        }
    };

    struct dock_panel_info
    {
        hashed_string_view title;
        bool closable{true};
    };

    class dock_space
    {
    public:
        dock_space();

        u32 root() const noexcept
        {
            return m_root;
        }

        const dock_node* get_node(u32 idx) const noexcept
        {
            return idx < m_nodes.size() && m_nodes[idx].alive ? &m_nodes[idx] : nullptr;
        }

        u32 add_panel(layout_id panelId,
            hashed_string_view title,
            u32 targetLeaf = invalid_dock_node,
            dock_zone zone = dock_zone::center,
            bool closable = true);

        bool close_panel(layout_id panelId);

        bool move_panel(layout_id panelId, u32 targetLeaf, dock_zone zone);

        u32 find_panel_leaf(layout_id panelId) const;

        void set_panel_info(layout_id panelId, hashed_string_view title, bool closable = true);

        u32 count_live_leaves() const;

        // Serializes/deserializes the dock tree structure (splits, ratios, tab order, active tabs).
        void save_layout(string_builder& out) const;
        bool load_layout(string_view data);

        // Renders the dockspace (splitters, tab bars, drag-to-dock overlays) and invokes
        // drawPanel(layout_id panelId, rect contentRect) for each leaf's active tab.
        void begin_dock_space(context& ctx, rect bounds);
        void end_dock_space(context& ctx);

        struct active_leaf_panel
        {
            u32 leafIndex;
            layout_id panelId;
            rect contentRect;
        };

        span<const active_leaf_panel> get_visible_panels() const
        {
            return m_visiblePanels;
        }

    private:
        u32 allocate_node();
        u32 split_leaf(u32 leafIdx, dock_zone zone, layout_id newPanelId);
        void prune_empty_leaf(u32 leafIdx);
        void resolve_node(context& ctx, u32 nodeIdx, rect bounds);
        dock_zone compute_drop_zone(rect leafRect, vec2 mousePos) const;
        rect compute_zone_preview_rect(rect leafRect, dock_zone zone) const;

    private:
        dynamic_array<dock_node> m_nodes;
        unordered_map<layout_id, dock_panel_info> m_panels;
        dynamic_array<active_leaf_panel> m_visiblePanels;
        u32 m_root{invalid_dock_node};
        u32 m_draggingSplitter{invalid_dock_node};
        layout_id m_draggingTab{};
        u32 m_hoveredDropLeaf{invalid_dock_node};
        dock_zone m_hoveredDropZone{dock_zone::none};
    };
}
