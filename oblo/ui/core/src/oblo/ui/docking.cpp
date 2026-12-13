#include <oblo/ui/docking.hpp>

#include <oblo/core/string/string_builder.hpp>
#include <oblo/core/utility.hpp>

#include <charconv>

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

    h32<dock_node> dock_space::allocate_node()
    {
        for (u32 i = 0; i < m_nodes.size(); ++i)
        {
            if (!m_nodes[i].alive)
            {
                m_nodes[i] = dock_node{};
                return h32<dock_node>{i + 1u};
            }
        }

        m_nodes.emplace_back();
        return h32<dock_node>{m_nodes.size32()};
    }

    h32<dock_node> dock_space::find_panel_leaf(layout_id panelId) const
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
                    return h32<dock_node>{i + 1u};
                }
            }
        }

        return {};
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

    h32<dock_node> dock_space::add_panel(
        layout_id panelId, hashed_string_view title, h32<dock_node> targetLeaf, dock_zone zone, bool closable)
    {
        m_panels[panelId] = {title, closable};

        if (!m_root)
        {
            m_root = allocate_node();
        }

        dock_node* leaf = get_node_mut(targetLeaf);
        if (!leaf || !leaf->is_leaf())
        {
            targetLeaf = m_root;
            while (dock_node* cur = get_node_mut(targetLeaf))
            {
                if (cur->is_leaf())
                {
                    leaf = cur;
                    break;
                }
                targetLeaf = cur->childA;
            }
        }

        if (leaf->tabs.empty() || zone == dock_zone::center || zone == dock_zone::none)
        {
            leaf->tabs.push_back(panelId);
            leaf->activeTab = leaf->tabs.size32() - 1u;
            return targetLeaf;
        }

        return split_leaf(targetLeaf, zone, panelId);
    }

    h32<dock_node> dock_space::split_leaf(h32<dock_node> leaf, dock_zone zone, layout_id newPanelId)
    {
        const h32<dock_node> existingChild = allocate_node();
        const h32<dock_node> newChild = allocate_node();

        auto& existingNode = *get_node_mut(existingChild);
        auto& newNode = *get_node_mut(newChild);
        auto& parentNode = *get_node_mut(leaf);

        existingNode.tabs = std::move(parentNode.tabs);
        existingNode.activeTab = parentNode.activeTab;
        existingNode.parent = leaf;

        newNode.tabs.push_back(newPanelId);
        newNode.activeTab = 0;
        newNode.parent = leaf;

        parentNode.tabs.clear();
        parentNode.activeTab = 0;
        parentNode.splitRatio = 0.5f;

        switch (zone)
        {
        case dock_zone::left:
            parentNode.axis = dock_split_axis::horizontal;
            parentNode.childA = newChild;
            parentNode.childB = existingChild;
            break;
        case dock_zone::right:
            parentNode.axis = dock_split_axis::horizontal;
            parentNode.childA = existingChild;
            parentNode.childB = newChild;
            break;
        case dock_zone::top:
            parentNode.axis = dock_split_axis::vertical;
            parentNode.childA = newChild;
            parentNode.childB = existingChild;
            break;
        case dock_zone::bottom:
        default:
            parentNode.axis = dock_split_axis::vertical;
            parentNode.childA = existingChild;
            parentNode.childB = newChild;
            break;
        }

        return newChild;
    }

    void dock_space::prune_empty_leaf(h32<dock_node> leaf)
    {
        dock_node* const leafNode = get_node_mut(leaf);
        if (!leafNode || !leafNode->tabs.empty())
        {
            return;
        }

        const h32<dock_node> parentHandle = leafNode->parent;
        dock_node* const parent = get_node_mut(parentHandle);
        if (!parent)
        {
            return;
        }

        const h32<dock_node> siblingHandle = (parent->childA == leaf) ? parent->childB : parent->childA;
        const h32<dock_node> grandParentHandle = parent->parent;

        leafNode->alive = false;
        parent->alive = false;
        if (dock_node* const sibling = get_node_mut(siblingHandle))
        {
            sibling->parent = grandParentHandle;
        }

        if (!grandParentHandle)
        {
            m_root = siblingHandle;
        }
        else if (dock_node* const gp = get_node_mut(grandParentHandle))
        {
            if (gp->childA == parentHandle)
            {
                gp->childA = siblingHandle;
            }
            else
            {
                gp->childB = siblingHandle;
            }
        }
    }

    bool dock_space::close_panel(layout_id panelId)
    {
        const h32<dock_node> leafHandle = find_panel_leaf(panelId);
        dock_node* const leaf = get_node_mut(leafHandle);
        if (!leaf)
        {
            return false;
        }

        for (u32 i = 0; i < leaf->tabs.size(); ++i)
        {
            if (leaf->tabs[i] == panelId)
            {
                leaf->tabs.erase(leaf->tabs.begin() + i);
                if (leaf->activeTab >= leaf->tabs.size() && !leaf->tabs.empty())
                {
                    leaf->activeTab = leaf->tabs.size32() - 1u;
                }
                break;
            }
        }

        prune_empty_leaf(leafHandle);
        return true;
    }

    bool dock_space::move_panel(layout_id panelId, h32<dock_node> targetLeaf, dock_zone zone)
    {
        dock_node* const dstCheck = get_node_mut(targetLeaf);
        if (zone == dock_zone::none || !dstCheck || !dstCheck->is_leaf())
        {
            return false;
        }

        const h32<dock_node> srcLeaf = find_panel_leaf(panelId);
        dock_node* const src = get_node_mut(srcLeaf);
        if (!src)
        {
            return false;
        }

        if (srcLeaf == targetLeaf && src->tabs.size() == 1)
        {
            return false;
        }

        for (u32 i = 0; i < src->tabs.size(); ++i)
        {
            if (src->tabs[i] == panelId)
            {
                src->tabs.erase(src->tabs.begin() + i);
                if (src->activeTab >= src->tabs.size() && !src->tabs.empty())
                {
                    src->activeTab = src->tabs.size32() - 1u;
                }
                break;
            }
        }

        if (zone == dock_zone::center)
        {
            auto& dst = *get_node_mut(targetLeaf);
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
        m_hoveredDropLeaf = {};
        m_hoveredDropZone = dock_zone::none;

        if (!ctx.mouse_down_this_frame(mouse_key::left))
        {
            m_draggingSplitter = {};
        }

        if (get_node_mut(m_root))
        {
            resolve_node(ctx, m_root, bounds);
        }
    }

    void dock_space::resolve_node(context& ctx, h32<dock_node> nodeHandle, rect bounds)
    {
        dock_node* const nodePtr = get_node_mut(nodeHandle);
        if (!nodePtr)
        {
            return;
        }
        auto& node = *nodePtr;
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
            if (hoveredSplitter || m_draggingSplitter == nodeHandle)
            {
                ctx.set_cursor(
                    node.axis == dock_split_axis::horizontal ? cursor_shape::resize_ew : cursor_shape::resize_ns);
            }

            if (hoveredSplitter && ctx.mouse_clicked_this_frame(mouse_key::left))
            {
                m_draggingSplitter = nodeHandle;
            }

            if (m_draggingSplitter == nodeHandle && ctx.mouse_down_this_frame(mouse_key::left))
            {
                if (node.axis == dock_split_axis::horizontal && bounds.width > splitter_thickness)
                {
                    node.splitRatio =
                        min(max((ctx.mouse_position().x - bounds.x) / (bounds.width - splitter_thickness), 0.1f), 0.9f);
                }
                else if (node.axis == dock_split_axis::vertical && bounds.height > splitter_thickness)
                {
                    node.splitRatio =
                        min(max((ctx.mouse_position().y - bounds.y) / (bounds.height - splitter_thickness), 0.1f),
                            0.9f);
                }
            }

            draw_command splitCmd{};
            splitCmd.kind = draw_command_kind::rect;
            splitCmd.fill = (hoveredSplitter || m_draggingSplitter == nodeHandle) ? t.accent : t.border;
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
        u32 firstLiveTab = 0;
        bool hasLiveTab = false;
        for (u32 i = 0; i < node.tabs.size(); ++i)
        {
            if (m_panels.contains(node.tabs[i]))
            {
                firstLiveTab = i;
                hasLiveTab = true;
                break;
            }
        }

        if (!hasLiveTab)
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
                m_hoveredDropLeaf = nodeHandle;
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
            m_visiblePanels.push_back({nodeHandle, node.tabs[node.activeTab], contentRect});
        }
    }

    void dock_space::end_dock_space(context& ctx)
    {
        if (m_draggingTab)
        {
            if (const dock_node* const dropNode = get_node(m_hoveredDropLeaf);
                dropNode && m_hoveredDropZone != dock_zone::none)
            {
                const theme& t = ctx.get_theme();
                const rect preview = compute_zone_preview_rect(dropNode->lastRect, m_hoveredDropZone);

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
        constexpr u32 layout_version = 2;
        out.format("oblo_dock {} {} {}\n", layout_version, m_root.value, m_nodes.size());
        for (const auto& n : m_nodes)
        {
            out.format("N {} {} {} {} {} {:.4f} {} {}",
                n.alive ? 1u : 0u,
                n.parent.value,
                n.childA.value,
                n.childB.value,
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

        if (nextToken(data) != "oblo_dock")
        {
            return false;
        }

        u32 version = 0;
        u32 rootVal = 0;
        u32 nodeCount = 0;
        if (!parseU32(version) || version != 2 || !parseU32(rootVal) || !parseU32(nodeCount) || nodeCount == 0 ||
            nodeCount > 1024)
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

            if (!parseU32(alive) || !parseU32(n.parent.value) || !parseU32(n.childA.value) ||
                !parseU32(n.childB.value) || !parseU32(axis) || !parseF32(n.splitRatio) || !parseU32(n.activeTab) ||
                !parseU32(tabCount) || tabCount > 256)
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

        if (rootVal > loaded.size())
        {
            return false;
        }

        m_nodes = std::move(loaded);
        m_root = h32<dock_node>{rootVal};
        m_draggingSplitter = {};
        m_draggingTab = {};
        return true;
    }
}
