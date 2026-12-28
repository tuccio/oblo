#pragma once

#include <oblo/core/dynamic_array.hpp>
#include <oblo/core/flat_hash_map.hpp>
#include <oblo/core/handle.hpp>
#include <oblo/core/string/hashed_string_view.hpp>
#include <oblo/ui/ui.hpp>

namespace oblo
{
    class string_builder;
}

namespace oblo::ui
{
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
        h32<dock_node> parent{};
        h32<dock_node> childA{};
        h32<dock_node> childB{};
        dock_split_axis axis{dock_split_axis::horizontal};
        f32 splitRatio{0.5f};
        dynamic_array<layout_id> tabs;
        u32 activeTab{0};
        rect lastRect{};
        bool alive{true};

        bool is_leaf() const noexcept
        {
            return !childA && !childB;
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

        h32<dock_node> root() const noexcept
        {
            return m_root;
        }

        const dock_node* get_node(h32<dock_node> handle) const noexcept
        {
            return handle && handle.value <= m_nodes.size() && m_nodes[handle.value - 1u].alive
                ? &m_nodes[handle.value - 1u]
                : nullptr;
        }

        h32<dock_node> add_panel(layout_id panelId,
            hashed_string_view title,
            h32<dock_node> targetLeaf = {},
            dock_zone zone = dock_zone::center,
            bool closable = true,
            f32 splitRatio = 0.5f);

        bool close_panel(layout_id panelId);

        bool focus_panel(layout_id panelId);

        bool move_panel(layout_id panelId, h32<dock_node> targetLeaf, dock_zone zone);

        void undock_panel(layout_id panelId, rect bounds);

        void set_floating_bounds(layout_id panelId, rect bounds);

        bool try_get_last_floating_bounds(layout_id panelId, rect& outBounds) const;

        bool is_floating(layout_id panelId) const;

        void set_maximized_panel(layout_id panelId);
        void toggle_maximized_panel(layout_id panelId);
        layout_id maximized_panel() const noexcept
        {
            return m_maximizedPanel;
        }

        h32<dock_node> find_panel_leaf(layout_id panelId) const;

        void set_panel_info(layout_id panelId, hashed_string_view title, bool closable = true);

        u32 count_live_leaves() const;

        // Serializes/deserializes the dock tree structure (splits, ratios, tab order, active tabs).
        void save_layout(string_builder& out) const;
        bool load_layout(string_view data);

        void begin_dock_space(context& ctx, rect bounds);
        void end_dock_space(context& ctx);

        struct active_leaf_panel
        {
            h32<dock_node> leaf;
            layout_id panelId;
            rect contentRect;
            z_order zOrder{draw_layer::docked, 0, 0};
        };

        struct floating_panel
        {
            layout_id panelId{};
            rect bounds{};
        };

        span<const active_leaf_panel> get_visible_panels() const
        {
            return m_visiblePanels;
        }

        span<const floating_panel> get_floating_panels() const
        {
            return m_floatingPanels;
        }

        void set_external_floating_windows(bool enabled) noexcept
        {
            m_externalFloating = enabled;
        }

        bool preview_and_dock_external(context& ctx, layout_id panelId, vec2 mainClientPos, bool commit);

    private:
        dock_node* get_node_mut(h32<dock_node> handle) noexcept
        {
            return handle && handle.value <= m_nodes.size() && m_nodes[handle.value - 1u].alive
                ? &m_nodes[handle.value - 1u]
                : nullptr;
        }

        h32<dock_node> allocate_node();
        h32<dock_node> split_leaf(h32<dock_node> leaf, dock_zone zone, layout_id newPanelId, f32 splitRatio = 0.5f);
        void prune_empty_leaf(h32<dock_node> leaf);
        void resolve_node(context& ctx, h32<dock_node> nodeHandle, rect bounds);
        dock_zone compute_drop_zone(rect leafRect, vec2 mousePos) const;
        rect compute_zone_preview_rect(rect leafRect, dock_zone zone) const;

    private:
        dynamic_array<dock_node> m_nodes;
        flat_hash_map<layout_id, dock_panel_info> m_panels;
        dynamic_array<active_leaf_panel> m_visiblePanels;
        dynamic_array<floating_panel> m_floatingPanels;
        flat_hash_map<layout_id, rect> m_lastFloatingBounds;
        h32<dock_node> m_root{};
        layout_id m_maximizedPanel{};
        h32<dock_node> m_draggingSplitter{};
        layout_id m_draggingTab{};
        h32<dock_node> m_draggingTabOriginLeaf{};
        vec2 m_dragStartPos{};
        layout_id m_draggingFloating{};
        layout_id m_resizingFloating{};
        vec2 m_floatingDragOffset{};
        h32<dock_node> m_hoveredDropLeaf{};
        dock_zone m_hoveredDropZone{dock_zone::none};
        layout_id m_externalDockPanel{};
        h32<dock_node> m_externalDockLeaf{};
        dock_zone m_externalDockZone{dock_zone::none};
        vec2 m_externalDockAnchorPos{};
        f32 m_externalDockHoverTime{0.f};
        bool m_externalFloating{};
    };
}
