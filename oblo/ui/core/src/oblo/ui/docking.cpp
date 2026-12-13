#include <oblo/ui/docking.hpp>

#include <oblo/core/string/string_builder.hpp>

#include <charconv>

#include <oblo/core/utility.hpp>

namespace oblo::ui
{
    namespace
    {
        constexpr f32 splitter_thickness = 4.f;
        constexpr f32 tab_bar_height = 26.f;
    }

    dock_space::dock_space()
    {
        m_root = allocate_node();
    }

    u32 dock_space::allocate_node()
    {
        for (u32 i = 0; i < m_nodes.size(); ++i)
        {
            if (!m_nodes[i].alive)
            {
                m_nodes[i] = dock_node{};
                return i;
            }
        }

        m_nodes.emplace_back();
        return m_nodes.size32() - 1u;
    }

    u32 dock_space::find_panel_leaf(layout_id panelId) const
    {
        for (u32 i = 0; i < m_nodes.size(); ++i)
        {
            const auto& n = m_nodes[i];
            if (!n.alive || !n.is_leaf())
            {
                continue;
            }

            for (const layout_id tab : n.tabs)
            {
                if (tab == panelId)
                {
                    return i;
                }
            }
        }

        return invalid_dock_node;
    }

    u32 dock_space::count_live_leaves() const
    {
        u32 count = 0;
        for (const auto& n : m_nodes)
        {
            if (n.alive && n.is_leaf())
            {
                ++count;
            }
        }
        return count;
    }

    u32 dock_space::add_panel(
        layout_id panelId, hashed_string_view title, u32 targetLeaf, dock_zone zone, bool closable)
    {
        m_panels[panelId] = {title, closable};

        if (m_root == invalid_dock_node)
        {
            m_root = allocate_node();
        }

        if (targetLeaf == invalid_dock_node || targetLeaf >= m_nodes.size() || !m_nodes[targetLeaf].alive ||
            !m_nodes[targetLeaf].is_leaf())
        {
            targetLeaf = m_root;
            while (!m_nodes[targetLeaf].is_leaf())
            {
                targetLeaf = m_nodes[targetLeaf].childA;
            }
        }

        auto& leaf = m_nodes[targetLeaf];
        if (leaf.tabs.empty() || zone == dock_zone::center || zone == dock_zone::none)
        {
            leaf.tabs.push_back(panelId);
            leaf.activeTab = leaf.tabs.size32() - 1u;
            return targetLeaf;
        }

        return split_leaf(targetLeaf, zone, panelId);
    }

    u32 dock_space::split_leaf(u32 leafIdx, dock_zone zone, layout_id newPanelId)
    {
        const u32 existingChildIdx = allocate_node();
        const u32 newChildIdx = allocate_node();

        // Move existing leaf's tabs into existingChildIdx.
        m_nodes[existingChildIdx].tabs = std::move(m_nodes[leafIdx].tabs);
        m_nodes[existingChildIdx].activeTab = m_nodes[leafIdx].activeTab;
        m_nodes[existingChildIdx].parent = leafIdx;

        m_nodes[newChildIdx].tabs.push_back(newPanelId);
        m_nodes[newChildIdx].activeTab = 0;
        m_nodes[newChildIdx].parent = leafIdx;

        auto& parentNode = m_nodes[leafIdx];
        parentNode.tabs.clear();
        parentNode.activeTab = 0;
        parentNode.splitRatio = 0.5f;

        switch (zone)
        {
        case dock_zone::left:
            parentNode.axis = dock_split_axis::horizontal;
            parentNode.childA = newChildIdx;
            parentNode.childB = existingChildIdx;
            break;
        case dock_zone::right:
            parentNode.axis = dock_split_axis::horizontal;
            parentNode.childA = existingChildIdx;
            parentNode.childB = newChildIdx;
            break;
        case dock_zone::top:
            parentNode.axis = dock_split_axis::vertical;
            parentNode.childA = newChildIdx;
            parentNode.childB = existingChildIdx;
            break;
        case dock_zone::bottom:
        default:
            parentNode.axis = dock_split_axis::vertical;
            parentNode.childA = existingChildIdx;
            parentNode.childB = newChildIdx;
            break;
        }

        return newChildIdx;
    }

    void dock_space::prune_empty_leaf(u32 leafIdx)
    {
        if (leafIdx == invalid_dock_node || !m_nodes[leafIdx].alive || !m_nodes[leafIdx].tabs.empty())
        {
            return;
        }

        const u32 parentIdx = m_nodes[leafIdx].parent;
        if (parentIdx == invalid_dock_node)
        {
            // Keep root leaf alive even when empty.
            return;
        }

        const auto& parent = m_nodes[parentIdx];
        const u32 siblingIdx = (parent.childA == leafIdx) ? parent.childB : parent.childA;
        const u32 grandParentIdx = parent.parent;

        m_nodes[leafIdx].alive = false;
        m_nodes[parentIdx].alive = false;
        m_nodes[siblingIdx].parent = grandParentIdx;

        if (grandParentIdx == invalid_dock_node)
        {
            m_root = siblingIdx;
        }
        else
        {
            auto& gp = m_nodes[grandParentIdx];
            if (gp.childA == parentIdx)
            {
                gp.childA = siblingIdx;
            }
            else
            {
                gp.childB = siblingIdx;
            }
        }
    }

    bool dock_space::close_panel(layout_id panelId)
    {
        const u32 leafIdx = find_panel_leaf(panelId);
        if (leafIdx == invalid_dock_node)
        {
            return false;
        }

        auto& leaf = m_nodes[leafIdx];
        for (u32 i = 0; i < leaf.tabs.size(); ++i)
        {
            if (leaf.tabs[i] == panelId)
            {
                leaf.tabs.erase(leaf.tabs.begin() + i);
                if (leaf.activeTab >= leaf.tabs.size() && !leaf.tabs.empty())
                {
                    leaf.activeTab = leaf.tabs.size32() - 1u;
                }
                break;
            }
        }

        prune_empty_leaf(leafIdx);
        return true;
    }

    bool dock_space::move_panel(layout_id panelId, u32 targetLeaf, dock_zone zone)
    {
        if (zone == dock_zone::none || targetLeaf >= m_nodes.size() || !m_nodes[targetLeaf].alive ||
            !m_nodes[targetLeaf].is_leaf())
        {
            return false;
        }

        const u32 srcLeaf = find_panel_leaf(panelId);
        if (srcLeaf == invalid_dock_node)
        {
            return false;
        }

        // No-op if dropping the sole tab of a leaf back onto itself.
        if (srcLeaf == targetLeaf && m_nodes[srcLeaf].tabs.size() == 1)
        {
            return false;
        }

        // Remove from source leaf first (without pruning yet so targetLeaf stays valid).
        auto& src = m_nodes[srcLeaf];
        for (u32 i = 0; i < src.tabs.size(); ++i)
        {
            if (src.tabs[i] == panelId)
            {
                src.tabs.erase(src.tabs.begin() + i);
                if (src.activeTab >= src.tabs.size() && !src.tabs.empty())
                {
                    src.activeTab = src.tabs.size32() - 1u;
                }
                break;
            }
        }

        if (zone == dock_zone::center)
        {
            auto& dst = m_nodes[targetLeaf];
            dst.tabs.push_back(panelId);
            dst.activeTab = dst.tabs.size32() - 1u;
        }
        else
        {
            split_leaf(targetLeaf, zone, panelId);
        }

        if (srcLeaf != targetLeaf)
        {
            prune_empty_leaf(srcLeaf);
        }

        return true;
    }

    dock_zone dock_space::compute_drop_zone(rect r, vec2 p) const
    {
        if (!r.contains(p) || r.width <= 1.f || r.height <= 1.f)
        {
            return dock_zone::none;
        }

        const f32 nx = (p.x - r.x) / r.width;
        const f32 ny = (p.y - r.y) / r.height;

        constexpr f32 edge = 0.25f;
        if (nx < edge)
        {
            return dock_zone::left;
        }
        if (nx > 1.f - edge)
        {
            return dock_zone::right;
        }
        if (ny < edge)
        {
            return dock_zone::top;
        }
        if (ny > 1.f - edge)
        {
            return dock_zone::bottom;
        }

        return dock_zone::center;
    }

    rect dock_space::compute_zone_preview_rect(rect r, dock_zone zone) const
    {
        switch (zone)
        {
        case dock_zone::left:
            return {r.x, r.y, r.width * 0.5f, r.height};
        case dock_zone::right:
            return {r.x + r.width * 0.5f, r.y, r.width * 0.5f, r.height};
        case dock_zone::top:
            return {r.x, r.y, r.width, r.height * 0.5f};
        case dock_zone::bottom:
            return {r.x, r.y + r.height * 0.5f, r.width, r.height * 0.5f};
        case dock_zone::center:
        default:
            return r;
        }
    }

    void dock_space::begin_dock_space(context& ctx, rect bounds)
    {
        m_visiblePanels.clear();
        m_hoveredDropLeaf = invalid_dock_node;
        m_hoveredDropZone = dock_zone::none;

        if (!ctx.mouse_down_this_frame(mouse_key::left))
        {
            m_draggingSplitter = invalid_dock_node;
        }

        if (m_root != invalid_dock_node && m_nodes[m_root].alive)
        {
            resolve_node(ctx, m_root, bounds);
        }
    }

    void dock_space::resolve_node(context& ctx, u32 nodeIdx, rect bounds)
    {
        auto& node = m_nodes[nodeIdx];
        node.lastRect = bounds;

        const theme& t = ctx.get_theme();

        if (!node.is_leaf())
        {
            rect rectA{};
            rect rectB{};
            rect splitterRect{};

            if (node.axis == dock_split_axis::horizontal)
            {
                const f32 availW = max(bounds.width - splitter_thickness, 0.f);
                const f32 wA = availW * node.splitRatio;
                const f32 wB = availW - wA;
                rectA = {bounds.x, bounds.y, wA, bounds.height};
                splitterRect = {bounds.x + wA, bounds.y, splitter_thickness, bounds.height};
                rectB = {bounds.x + wA + splitter_thickness, bounds.y, wB, bounds.height};
            }
            else
            {
                const f32 availH = max(bounds.height - splitter_thickness, 0.f);
                const f32 hA = availH * node.splitRatio;
                const f32 hB = availH - hA;
                rectA = {bounds.x, bounds.y, bounds.width, hA};
                splitterRect = {bounds.x, bounds.y + hA, bounds.width, splitter_thickness};
                rectB = {bounds.x, bounds.y + hA + splitter_thickness, bounds.width, hB};
            }

            const bool hoveredSplitter = splitterRect.contains(ctx.mouse_position());
            if (hoveredSplitter || m_draggingSplitter == nodeIdx)
            {
                ctx.set_cursor(
                    node.axis == dock_split_axis::horizontal ? cursor_shape::resize_ew : cursor_shape::resize_ns);
            }

            if (hoveredSplitter && ctx.mouse_clicked_this_frame(mouse_key::left))
            {
                m_draggingSplitter = nodeIdx;
            }

            if (m_draggingSplitter == nodeIdx && ctx.mouse_down_this_frame(mouse_key::left))
            {
                if (node.axis == dock_split_axis::horizontal && bounds.width > splitter_thickness)
                {
                    node.splitRatio =
                        min(max((ctx.mouse_position().x - bounds.x) / (bounds.width - splitter_thickness), 0.1f), 0.9f);
                }
                else if (node.axis == dock_split_axis::vertical && bounds.height > splitter_thickness)
                {
                    node.splitRatio =
                        min(max((ctx.mouse_position().y - bounds.y) / (bounds.height - splitter_thickness), 0.1f), 0.9f);
                }
            }

            draw_command splitCmd{};
            splitCmd.kind = draw_command_kind::rect;
            splitCmd.fill = (hoveredSplitter || m_draggingSplitter == nodeIdx) ? t.accent : t.border;
            splitCmd.rect = {.bounds = splitterRect};
            ctx.add_draw_command(splitCmd, 5.f);

            resolve_node(ctx, node.childA, rectA);
            resolve_node(ctx, node.childB, rectB);
            return;
        }

        // Leaf node: draw panel frame + tab bar + record active panel content rect.
        draw_command bgCmd{};
        bgCmd.kind = draw_command_kind::rect;
        bgCmd.fill = t.windowBg;
        bgCmd.rect = {
            .bounds = bounds,
            .borderColor = t.border,
            .borderWidth = 1.f,
        };
        ctx.add_draw_command(bgCmd, 0.f);

        // Check if any tabs in this leaf are currently registered (live). Saved layouts may
        // contain placeholder tabs for panels that aren't open yet (e.g. before a scene loads).
        u32 firstLiveTab = ~u32{};
        for (u32 i = 0; i < node.tabs.size(); ++i)
        {
            if (m_panels.contains(node.tabs[i]))
            {
                firstLiveTab = i;
                break;
            }
        }

        if (firstLiveTab == ~u32{})
        {
            return;
        }

        if (node.activeTab >= node.tabs.size() || !m_panels.contains(node.tabs[node.activeTab]))
        {
            node.activeTab = firstLiveTab;
        }

        const rect tabBarRect{bounds.x, bounds.y, bounds.width, min(tab_bar_height, bounds.height)};
        draw_command tabBarCmd{};
        tabBarCmd.kind = draw_command_kind::rect;
        tabBarCmd.fill = t.panelBg;
        tabBarCmd.rect = {.bounds = tabBarRect};
        ctx.add_draw_command(tabBarCmd, 1.f, &bounds);

        // Render live tabs along tabBarRect.
        f32 tabX = tabBarRect.x + 4.f;
        layout_id panelToClose{};
        for (u32 i = 0; i < node.tabs.size(); ++i)
        {
            const layout_id tabId = node.tabs[i];
            const auto infoIt = m_panels.find(tabId);
            if (infoIt == m_panels.end())
            {
                continue;
            }
            const bool isActive = (i == node.activeTab);
            const hashed_string_view title = infoIt->second.title;
            const bool closable = infoIt->second.closable;

            const f32 tabW = min(140.f, max(72.f, f32(title.size()) * 8.f + (closable ? 36.f : 20.f)));
            const rect tabRect{tabX, tabBarRect.y + 2.f, tabW, tabBarRect.height - 2.f};
            const bool hoveredTab = tabRect.contains(ctx.mouse_position());

            draw_command tabCmd{};
            tabCmd.kind = draw_command_kind::rect;
            tabCmd.fill = isActive ? t.frameBgActive : (hoveredTab ? t.frameBgHovered : t.frameBg);
            tabCmd.rect = {.bounds = tabRect, .cornerRadius = {4.f, 4.f, 0.f, 0.f}};
            ctx.add_draw_command(tabCmd, 2.f, &tabBarRect);

            if (isActive)
            {
                draw_command accentCmd{};
                accentCmd.kind = draw_command_kind::rect;
                accentCmd.fill = t.accent;
                accentCmd.rect = {.bounds = {tabRect.x, tabRect.y, tabRect.width, 2.f}};
                ctx.add_draw_command(accentCmd, 3.f, &tabBarRect);
            }

            ctx.draw_text({tabRect.x + 8.f, tabRect.y + 5.f},
                title,
                isActive ? t.text : t.textDisabled,
                {},
                0,
                3.5f,
                &tabRect);

            if (hoveredTab && ctx.mouse_clicked_this_frame(mouse_key::left))
            {
                node.activeTab = i;
                m_draggingTab = tabId;
            }

            if (closable)
            {
                const rect closeRect{tabRect.x + tabRect.width - 18.f, tabRect.y + 4.f, 14.f, 14.f};
                const bool hoveredClose = closeRect.contains(ctx.mouse_position());
                ctx.draw_text({closeRect.x + 3.f, closeRect.y + 1.f},
                    "x",
                    hoveredClose ? t.text : t.textDisabled,
                    {},
                    0,
                    3.5f,
                    &tabRect);
                if (hoveredClose && ctx.mouse_clicked_this_frame(mouse_key::left))
                {
                    panelToClose = tabId;
                    m_draggingTab = {};
                }
            }

            tabX += tabW + 2.f;
        }

        if (panelToClose)
        {
            close_panel(panelToClose);
            return;
        }

        if (m_draggingTab &&
            (ctx.mouse_down_this_frame(mouse_key::left) || ctx.mouse_released_this_frame(mouse_key::left)))
        {
            const dock_zone z = compute_drop_zone(bounds, ctx.mouse_position());
            if (z != dock_zone::none)
            {
                m_hoveredDropLeaf = nodeIdx;
                m_hoveredDropZone = z;
            }
        }

        if (!node.tabs.empty() && node.activeTab < node.tabs.size())
        {
            const rect contentRect{
                bounds.x + 1.f,
                bounds.y + tabBarRect.height,
                max(bounds.width - 2.f, 0.f),
                max(bounds.height - tabBarRect.height - 1.f, 0.f),
            };
            m_visiblePanels.push_back({nodeIdx, node.tabs[node.activeTab], contentRect});
        }
    }

    void dock_space::end_dock_space(context& ctx)
    {
        if (m_draggingTab)
        {
            if (m_hoveredDropLeaf != invalid_dock_node && m_hoveredDropZone != dock_zone::none)
            {
                const theme& t = ctx.get_theme();
                const rect preview = compute_zone_preview_rect(m_nodes[m_hoveredDropLeaf].lastRect, m_hoveredDropZone);

                draw_command previewCmd{};
                previewCmd.kind = draw_command_kind::rect;
                previewCmd.fill = {t.accent.r, t.accent.g, t.accent.b, 0.25f};
                previewCmd.rect = {
                    .bounds = preview,
                    .borderColor = t.accent,
                    .borderWidth = 2.f,
                };
                ctx.add_draw_command(previewCmd, 350.f);

                if (ctx.mouse_released_this_frame(mouse_key::left))
                {
                    move_panel(m_draggingTab, m_hoveredDropLeaf, m_hoveredDropZone);
                    m_draggingTab = {};
                }
            }

            if (!ctx.mouse_down_this_frame(mouse_key::left))
            {
                m_draggingTab = {};
            }
        }
    }

    void dock_space::set_panel_info(layout_id panelId, hashed_string_view title, bool closable)
    {
        m_panels[panelId] = {title, closable};
    }

    void dock_space::save_layout(string_builder& out) const
    {
        out.format("oblo_dock_v1 {} {}\n", m_root, m_nodes.size());
        for (const auto& n : m_nodes)
        {
            out.format("N {} {} {} {} {} {:.4f} {} {}",
                n.alive ? 1u : 0u,
                n.parent,
                n.childA,
                n.childB,
                u32(n.axis),
                n.splitRatio,
                n.activeTab,
                n.tabs.size());
            for (const layout_id tab : n.tabs)
            {
                out.format(" {}", tab.value);
            }
            out.append("\n");
        }
    }

    bool dock_space::load_layout(string_view data)
    {
        auto nextToken = [](string_view& s) -> string_view
        {
            while (!s.empty() && (s[0] == ' ' || s[0] == '\t' || s[0] == '\r' || s[0] == '\n'))
            {
                s = s.substr(1);
            }
            usize i = 0;
            while (i < s.size() && s[i] != ' ' && s[i] != '\t' && s[i] != '\r' && s[i] != '\n')
            {
                ++i;
            }
            const string_view tok = s.substr(0, i);
            s = s.substr(i);
            return tok;
        };

        auto parseU32 = [&](u32& out) -> bool
        {
            const string_view tok = nextToken(data);
            if (tok.empty())
            {
                return false;
            }
            u32 v = 0;
            auto [ptr, ec] = std::from_chars(tok.data(), tok.data() + tok.size(), v);
            if (ec != std::errc{} || ptr != tok.data() + tok.size())
            {
                return false;
            }
            out = v;
            return true;
        };

        auto parseF32 = [&](f32& out) -> bool
        {
            const string_view tok = nextToken(data);
            if (tok.empty())
            {
                return false;
            }
            double v = 0.0;
            auto [ptr, ec] = std::from_chars(tok.data(), tok.data() + tok.size(), v);
            if (ec != std::errc{} || ptr != tok.data() + tok.size())
            {
                return false;
            }
            out = f32(v);
            return true;
        };

        if (nextToken(data) != "oblo_dock_v1")
        {
            return false;
        }

        u32 rootIdx = invalid_dock_node;
        u32 nodeCount = 0;
        if (!parseU32(rootIdx) || !parseU32(nodeCount) || nodeCount == 0 || nodeCount > 1024)
        {
            return false;
        }

        dynamic_array<dock_node> loaded;
        loaded.reserve(nodeCount);

        for (u32 i = 0; i < nodeCount; ++i)
        {
            if (nextToken(data) != "N")
            {
                return false;
            }

            dock_node n{};
            u32 alive = 0;
            u32 axis = 0;
            u32 tabCount = 0;

            if (!parseU32(alive) || !parseU32(n.parent) || !parseU32(n.childA) || !parseU32(n.childB) ||
                !parseU32(axis) || !parseF32(n.splitRatio) || !parseU32(n.activeTab) || !parseU32(tabCount) ||
                tabCount > 256)
            {
                return false;
            }

            n.alive = alive != 0;
            n.axis = axis == 1 ? dock_split_axis::vertical : dock_split_axis::horizontal;
            n.splitRatio = min(max(n.splitRatio, 0.1f), 0.9f);

            for (u32 t = 0; t < tabCount; ++t)
            {
                u32 tabVal = 0;
                if (!parseU32(tabVal))
                {
                    return false;
                }
                n.tabs.push_back(layout_id{tabVal});
            }

            if (!n.tabs.empty() && n.activeTab >= n.tabs.size())
            {
                n.activeTab = 0;
            }

            loaded.push_back(std::move(n));
        }

        if (rootIdx != invalid_dock_node && rootIdx >= loaded.size())
        {
            return false;
        }

        m_nodes = std::move(loaded);
        m_root = rootIdx;
        m_draggingSplitter = invalid_dock_node;
        m_draggingTab = {};
        return true;
    }
}
