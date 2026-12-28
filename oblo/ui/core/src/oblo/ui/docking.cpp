#include <oblo/ui/docking.hpp>

#include <oblo/core/string/string_builder.hpp>
#include <oblo/core/utility.hpp>

#include <charconv>

namespace oblo::ui
{
    namespace
    {
        constexpr f32 splitter_thickness = 3.f;
        constexpr f32 tab_bar_height = 28.f;
        constexpr f32 external_dock_hover_delay = 0.45f;
        constexpr f32 external_dock_dwell_radius = 12.f;

        void add_hit_box(context& ctx, layout_id id, const rect& r, z_order z = {})
        {
            const container_descriptor desc{
                .elementId = id,
                .width = fixed_size(max(r.width, 0.f)),
                .height = fixed_size(max(r.height, 0.f)),
                .floating =
                    {
                        .anchorPoint = alignment::top_left(),
                        .selfPoint = alignment::top_left(),
                        .offset = {r.x, r.y},
                        .layer = z.layer,
                        .layerGroup = z.group,
                        .localOffset = z.local,
                        .ignoreParentClip = true,
                        .anchorToViewport = true,
                    },
                .isFloating = true,
            };
            begin_container(ctx.get_layout(), desc);
            end_container(ctx.get_layout());
        }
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

    h32<dock_node> dock_space::add_panel(layout_id panelId,
        hashed_string_view title,
        h32<dock_node> targetLeaf,
        dock_zone zone,
        bool closable,
        f32 splitRatio)
    {
        m_panels[panelId] = {title, closable};

        if (const h32<dock_node> existingLeaf = find_panel_leaf(panelId))
        {
            return existingLeaf;
        }

        for (const auto& fp : m_floatingPanels)
        {
            if (fp.panelId == panelId)
            {
                return {};
            }
        }

        if (!m_root)
        {
            m_root = allocate_node();
        }

        dock_node* leaf = get_node_mut(targetLeaf);
        if (!leaf || !leaf->is_leaf())
        {
            targetLeaf = m_root;
            leaf = nullptr;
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

        if (!leaf)
        {
            m_root = allocate_node();
            targetLeaf = m_root;
            leaf = get_node_mut(m_root);
        }

        if (leaf->tabs.empty() || zone == dock_zone::center || zone == dock_zone::none)
        {
            leaf->tabs.push_back(panelId);
            leaf->activeTab = leaf->tabs.size32() - 1u;
            return targetLeaf;
        }

        return split_leaf(targetLeaf, zone, panelId, splitRatio);
    }

    h32<dock_node> dock_space::split_leaf(h32<dock_node> leaf, dock_zone zone, layout_id newPanelId, f32 splitRatio)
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
        parentNode.splitRatio = splitRatio;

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
        if (m_draggingTabOriginLeaf == leaf || m_draggingTabOriginLeaf == parentHandle)
        {
            m_draggingTabOriginLeaf = {};
        }
        if (m_draggingSplitter == leaf || m_draggingSplitter == parentHandle)
        {
            m_draggingSplitter = {};
        }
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
        if (m_maximizedPanel == panelId)
        {
            m_maximizedPanel = {};
        }

        if (m_draggingTab == panelId)
        {
            m_draggingTab = {};
            m_draggingTabOriginLeaf = {};
        }
        if (m_draggingFloating == panelId)
        {
            m_draggingFloating = {};
        }
        if (m_resizingFloating == panelId)
        {
            m_resizingFloating = {};
        }
        if (m_externalDockPanel == panelId)
        {
            m_externalDockPanel = {};
            m_externalDockLeaf = {};
            m_externalDockZone = dock_zone::none;
            m_externalDockHoverTime = 0.f;
        }

        for (usize i = 0; i < m_floatingPanels.size(); ++i)
        {
            if (m_floatingPanels[i].panelId == panelId)
            {
                m_lastFloatingBounds[panelId] = m_floatingPanels[i].bounds;
                m_floatingPanels.erase(m_floatingPanels.begin() + i);
                m_panels.erase(panelId);
                return true;
            }
        }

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

        m_panels.erase(panelId);
        prune_empty_leaf(leafHandle);
        return true;
    }

    bool dock_space::focus_panel(layout_id panelId)
    {
        for (const auto& floating : m_floatingPanels)
        {
            if (floating.panelId == panelId)
            {
                return true;
            }
        }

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
                leaf->activeTab = i;
                return true;
            }
        }

        return false;
    }

    bool dock_space::is_floating(layout_id panelId) const
    {
        for (const auto& fp : m_floatingPanels)
        {
            if (fp.panelId == panelId)
            {
                return true;
            }
        }
        return false;
    }

    void dock_space::undock_panel(layout_id panelId, rect bounds)
    {
        if (is_floating(panelId))
        {
            return;
        }

        const h32<dock_node> leafHandle = find_panel_leaf(panelId);
        if (dock_node* const node = get_node_mut(leafHandle))
        {
            for (usize i = 0; i < node->tabs.size(); ++i)
            {
                if (node->tabs[i] == panelId)
                {
                    node->tabs.erase(node->tabs.begin() + i);
                    if (node->activeTab >= node->tabs.size() && !node->tabs.empty())
                    {
                        node->activeTab = node->tabs.size32() - 1u;
                    }
                    break;
                }
            }
            if (node->tabs.empty())
            {
                prune_empty_leaf(leafHandle);
            }
        }

        m_floatingPanels.push_back({panelId, bounds});
    }

    void dock_space::set_floating_bounds(layout_id panelId, rect bounds)
    {
        m_lastFloatingBounds[panelId] = bounds;

        for (auto& fp : m_floatingPanels)
        {
            if (fp.panelId == panelId)
            {
                fp.bounds = bounds;
                return;
            }
        }
    }

    bool dock_space::try_get_last_floating_bounds(layout_id panelId, rect& outBounds) const
    {
        if (const auto it = m_lastFloatingBounds.find(panelId); it != m_lastFloatingBounds.end())
        {
            outBounds = it->second;
            return true;
        }
        return false;
    }

    bool dock_space::move_panel(layout_id panelId, h32<dock_node> targetLeaf, dock_zone zone)
    {
        dock_node* const dstCheck = get_node_mut(targetLeaf);
        if (zone == dock_zone::none || !dstCheck || !dstCheck->is_leaf())
        {
            return false;
        }

        bool wasFloating = false;
        for (usize i = 0; i < m_floatingPanels.size(); ++i)
        {
            if (m_floatingPanels[i].panelId == panelId)
            {
                m_floatingPanels.erase(m_floatingPanels.begin() + i);
                wasFloating = true;
                break;
            }
        }

        const h32<dock_node> srcLeaf = wasFloating ? h32<dock_node>{} : find_panel_leaf(panelId);
        dock_node* const src = get_node_mut(srcLeaf);
        if (!wasFloating && !src)
        {
            return false;
        }

        if (src && srcLeaf == targetLeaf && src->tabs.size() == 1)
        {
            return false;
        }

        if (src)
        {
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

        if (p.y < r.y + tab_bar_height)
        {
            return dock_zone::center;
        }

        const f32 edgeX = r.width * 0.25f;
        const f32 edgeY = r.height * 0.25f;

        if (p.x < r.x + edgeX)
        {
            return dock_zone::left;
        }
        if (p.x > r.x + r.width - edgeX)
        {
            return dock_zone::right;
        }
        if (p.y < r.y + tab_bar_height + edgeY)
        {
            return dock_zone::top;
        }
        if (p.y > r.y + r.height - edgeY)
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

    void dock_space::set_maximized_panel(layout_id panelId)
    {
        m_maximizedPanel = panelId;
    }

    void dock_space::toggle_maximized_panel(layout_id panelId)
    {
        if (m_maximizedPanel == panelId)
        {
            m_maximizedPanel = {};
        }
        else if (!is_floating(panelId))
        {
            m_maximizedPanel = panelId;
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

        if (m_maximizedPanel)
        {
            if (m_panels.find(m_maximizedPanel) != m_panels.end())
            {
                m_visiblePanels.push_back({
                    .leaf = find_panel_leaf(m_maximizedPanel),
                    .panelId = m_maximizedPanel,
                    .contentRect = bounds,
                    .zOrder = {draw_layer::docked, 0, 0},
                });
                return;
            }
            m_maximizedPanel = {};
        }

        if (get_node_mut(m_root))
        {
            resolve_node(ctx, m_root, bounds);
        }

        if (m_externalFloating)
        {
            return;
        }

        // Render floating (undocked) panels on top of docked leaves.
        const theme& t = ctx.get_theme();
        const vec2 mp = ctx.mouse_position();
        const bool mouseClicked = ctx.mouse_clicked_this_frame(mouse_key::left);
        const bool mouseDown = ctx.mouse_down_this_frame(mouse_key::left);

        if (!mouseDown)
        {
            if (m_draggingFloating && m_hoveredDropLeaf && m_hoveredDropZone != dock_zone::none)
            {
                const layout_id redockId = m_draggingFloating;
                m_draggingFloating = {};
                move_panel(redockId, m_hoveredDropLeaf, m_hoveredDropZone);
            }
            else
            {
                m_draggingFloating = {};
            }
            m_resizingFloating = {};
        }

        layout_id floatingToClose{};
        usize bringToFrontIdx = m_floatingPanels.size();

        const id_scope floatingScope{ctx, "dock_floating"};

        for (usize i = 0; i < m_floatingPanels.size(); ++i)
        {
            auto& fp = m_floatingPanels[i];
            const auto infoIt = m_panels.find(fp.panelId);
            if (infoIt == m_panels.end())
            {
                continue;
            }

            if (m_draggingFloating == fp.panelId && mouseDown)
            {
                fp.bounds.x = mp.x - m_floatingDragOffset.x;
                fp.bounds.y = max(bounds.y, mp.y - m_floatingDragOffset.y);
            }
            else if (m_resizingFloating == fp.panelId && mouseDown)
            {
                fp.bounds.width = max(200.f, mp.x - fp.bounds.x);
                fp.bounds.height = max(140.f, mp.y - fp.bounds.y);
            }

            const z_order baseZ{draw_layer::floating, u16(i), 0};
            const rect& r = fp.bounds;
            const rect titleBar{r.x, r.y, r.width, tab_bar_height};
            const rect closeRect{r.x + r.width - 20.f, r.y + 4.f, 15.f, 15.f};
            const rect resizeGrip{r.x + r.width - 12.f, r.y + r.height - 12.f, 12.f, 12.f};

            const id_scope fpScope{ctx, fp.panelId.value};
            const layout_id fpBodyId = ctx.make_id("body"_hsv);
            const layout_id fpTitleId = ctx.make_id("title"_hsv);
            const layout_id fpCloseId = ctx.make_id("close"_hsv);
            const layout_id fpResizeId = ctx.make_id("resize"_hsv);

            const bool closable = infoIt->second.closable;

            add_hit_box(ctx, fpBodyId, r, baseZ);
            add_hit_box(ctx, fpTitleId, titleBar, baseZ);
            if (closable)
            {
                add_hit_box(ctx, fpCloseId, closeRect, baseZ);
            }
            add_hit_box(ctx, fpResizeId, resizeGrip, baseZ);

            const layout_id pressedId = ctx.pressed_id();
            const bool pressedThisPanel = mouseClicked &&
                (pressedId == fpBodyId || pressedId == fpTitleId || pressedId == fpCloseId || pressedId == fpResizeId);
            if (pressedThisPanel)
            {
                bringToFrontIdx = i;
            }

            draw_command frameCmd{};
            frameCmd.kind = draw_command_kind::rect;
            frameCmd.fill = t.windowBg;
            frameCmd.rect = {
                .bounds = r,
                .cornerRadius = vec4::splat(8.f),
                .borderColor = t.border,
                .borderWidth = 1.f,
            };
            ctx.add_layer_draw_command(frameCmd, baseZ);

            draw_command titleCmd{};
            titleCmd.kind = draw_command_kind::rect;
            titleCmd.fill = t.panelBg;
            titleCmd.rect = {.bounds = titleBar, .cornerRadius = {8.f, 8.f, 0.f, 0.f}};
            ctx.add_layer_draw_command(titleCmd, baseZ, &r);

            const rect titleClip{titleBar.x + 8.f,
                titleBar.y,
                max(0.f, titleBar.width - (closable ? 30.f : 12.f)),
                titleBar.height};
            const bool hoveredClose = closable && ctx.is_hovered(fpCloseId);
            {
                const container_descriptor titleScope{
                    .width = fixed_size(0.f),
                    .height = fixed_size(0.f),
                    .floating = {.layer = baseZ.layer,
                        .layerGroup = baseZ.group,
                        .localOffset = baseZ.local,
                        .ignoreParentClip = true,
                        .anchorToViewport = true},
                    .isFloating = true,
                };
                begin_container(ctx.get_layout(), titleScope);
                ctx.draw_text({titleBar.x + 8.f, titleBar.y + 5.f}, infoIt->second.title, t.text, {}, 0, &titleClip);

                if (closable)
                {
                    if (hoveredClose)
                    {
                        draw_command closeBg{};
                        closeBg.kind = draw_command_kind::rect;
                        closeBg.fill = {1.f, 1.f, 1.f, 0.12f};
                        closeBg.rect = {.bounds = closeRect, .cornerRadius = vec4::splat(3.f)};
                        ctx.add_draw_command(closeBg, &r);
                    }
                    const f32 cx = closeRect.x + closeRect.width * 0.5f;
                    const f32 cy = closeRect.y + closeRect.height * 0.5f;
                    constexpr f32 half = 3.5f;
                    const color xCol = hoveredClose ? t.text : t.textDisabled;
                    ctx.draw_line({cx - half, cy - half}, {cx + half, cy + half}, xCol, 1.4f, &r);
                    ctx.draw_line({cx + half, cy - half}, {cx - half, cy + half}, xCol, 1.4f, &r);
                    if (ctx.was_clicked(fpCloseId))
                    {
                        floatingToClose = fp.panelId;
                    }
                }
                end_container(ctx.get_layout());
            }

            if (ctx.is_hovered(fpResizeId) || m_resizingFloating == fp.panelId)
            {
                ctx.set_cursor(cursor_shape::resize_nwse);
            }

            if (mouseClicked && pressedId == fpTitleId)
            {
                m_draggingFloating = fp.panelId;
                m_floatingDragOffset = {mp.x - r.x, mp.y - r.y};
            }
            else if (mouseClicked && pressedId == fpResizeId)
            {
                m_resizingFloating = fp.panelId;
            }

            if (floatingToClose != fp.panelId)
            {
                const rect contentRect{
                    r.x + 1.f,
                    r.y + tab_bar_height,
                    max(r.width - 2.f, 0.f),
                    max(r.height - tab_bar_height - 1.f, 0.f),
                };
                m_visiblePanels.push_back({{}, fp.panelId, contentRect, z_order{draw_layer::floating, u16(i), 1}});
            }
        }

        if (bringToFrontIdx + 1 < m_floatingPanels.size())
        {
            auto fp = m_floatingPanels[bringToFrontIdx];
            m_floatingPanels.erase(m_floatingPanels.begin() + bringToFrontIdx);
            m_floatingPanels.push_back(fp);
        }

        if (floatingToClose)
        {
            close_panel(floatingToClose);
        }
    }

    bool dock_space::preview_and_dock_external(context& ctx, layout_id panelId, vec2 mainClientPos, bool commit)
    {
        auto resetHover = [&]()
        {
            m_externalDockPanel = {};
            m_externalDockLeaf = {};
            m_externalDockZone = dock_zone::none;
            m_externalDockHoverTime = 0.f;
        };

        h32<dock_node> targetLeaf{};
        rect targetRect{};

        for (u32 i = 0; i < m_nodes.size32(); ++i)
        {
            const dock_node& n = m_nodes[i];
            if (n.alive && n.is_leaf() && n.lastRect.contains(mainClientPos))
            {
                targetLeaf = h32<dock_node>{i + 1u};
                targetRect = n.lastRect;
                break;
            }
        }

        if (!targetLeaf)
        {
            if (m_externalDockPanel == panelId)
            {
                resetHover();
            }
            return false;
        }

        const dock_zone zone = compute_drop_zone(targetRect, mainClientPos);
        if (zone == dock_zone::none)
        {
            if (m_externalDockPanel == panelId)
            {
                resetHover();
            }
            return false;
        }

        if (commit)
        {
            const bool armed = m_externalDockPanel == panelId && m_externalDockLeaf == targetLeaf &&
                m_externalDockZone == zone && m_externalDockHoverTime >= external_dock_hover_delay;
            resetHover();
            return armed ? move_panel(panelId, targetLeaf, zone) : false;
        }

        const f32 dx = mainClientPos.x - m_externalDockAnchorPos.x;
        const f32 dy = mainClientPos.y - m_externalDockAnchorPos.y;
        const bool movedTooFar = (dx * dx + dy * dy) > (external_dock_dwell_radius * external_dock_dwell_radius);

        if (m_externalDockPanel != panelId || m_externalDockLeaf != targetLeaf || m_externalDockZone != zone ||
            movedTooFar)
        {
            m_externalDockPanel = panelId;
            m_externalDockLeaf = targetLeaf;
            m_externalDockZone = zone;
            m_externalDockAnchorPos = mainClientPos;
            m_externalDockHoverTime = 0.f;
            return false;
        }

        m_externalDockHoverTime += ctx.dt_seconds();
        if (m_externalDockHoverTime < external_dock_hover_delay)
        {
            return false;
        }

        const theme& t = ctx.get_theme();
        const rect preview = compute_zone_preview_rect(targetRect, zone);
        draw_command previewCmd{};
        previewCmd.kind = draw_command_kind::rect;
        previewCmd.fill = {t.accent.r, t.accent.g, t.accent.b, 0.25f};
        previewCmd.rect = {
            .bounds = preview,
            .cornerRadius = vec4::splat(4.f),
            .borderColor = t.accent,
            .borderWidth = 2.f,
        };
        ctx.add_layer_draw_command(previewCmd, draw_layer::overlay);
        return false;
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

            layout_id splitterId{};
            {
                const id_scope splitterScope{ctx, "dock_splitter"};
                splitterId = ctx.make_id(nodeHandle.value);
            }
            add_hit_box(ctx, splitterId, splitterRect);

            const bool hoveredSplitter = ctx.is_hovered(splitterId);
            if (hoveredSplitter || m_draggingSplitter == nodeHandle)
            {
                ctx.set_cursor(
                    node.axis == dock_split_axis::horizontal ? cursor_shape::resize_ew : cursor_shape::resize_ns);
            }

            if (ctx.mouse_clicked_this_frame(mouse_key::left) && ctx.pressed_id() == splitterId)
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
            splitCmd.fill = (hoveredSplitter || m_draggingSplitter == nodeHandle) ? t.accent : t.windowBg;
            splitCmd.rect = {.bounds = splitterRect};
            ctx.add_draw_command(splitCmd);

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
        ctx.add_draw_command(bgCmd);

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
        tabBarCmd.fill = t.windowBg;
        tabBarCmd.rect = {.bounds = tabBarRect};
        ctx.add_draw_command(tabBarCmd, &bounds);

        // Subtle 1px hairline separating the tab strip from panel content.
        draw_command tabBorderCmd{};
        tabBorderCmd.kind = draw_command_kind::rect;
        tabBorderCmd.fill = t.border;
        tabBorderCmd.rect = {.bounds = {tabBarRect.x, tabBarRect.y + tabBarRect.height - 1.f, tabBarRect.width, 1.f}};
        ctx.add_draw_command(tabBorderCmd, &bounds);

        // Render live tabs along tabBarRect.
        const id_scope tabsScope{ctx, "dock_tabs"};
        f32 tabX = tabBarRect.x + 2.f;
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

            const f32 tabW = min(156.f, max(76.f, f32(title.size()) * 7.6f + (closable ? 38.f : 22.f)));
            const rect tabRect{tabX, tabBarRect.y + 3.f, tabW, tabBarRect.height - 3.f};
            const rect closeRect{
                tabRect.x + tabRect.width - 19.f,
                tabRect.y + (tabRect.height - 15.f) * 0.5f,
                15.f,
                15.f,
            };

            const id_scope tabScope{ctx, tabId.value};
            const layout_id tabHitId = ctx.make_id("tab"_hsv);
            const layout_id closeHitId = ctx.make_id("close"_hsv);

            add_hit_box(ctx, tabHitId, tabRect);
            if (closable)
            {
                add_hit_box(ctx, closeHitId, closeRect);
            }

            const bool hoveredClose = closable && ctx.is_hovered(closeHitId);
            const bool hoveredTab = ctx.is_hovered(tabHitId) || hoveredClose;

            if (isActive)
            {
                draw_command tabCmd{};
                tabCmd.kind = draw_command_kind::rect;
                tabCmd.fill = t.panelBg;
                tabCmd.rect = {.bounds = tabRect, .cornerRadius = {6.f, 6.f, 0.f, 0.f}};
                ctx.add_draw_command(tabCmd, &tabBarRect);
            }
            else if (hoveredTab)
            {
                draw_command tabCmd{};
                tabCmd.kind = draw_command_kind::rect;
                tabCmd.fill = {1.f, 1.f, 1.f, 0.05f};
                tabCmd.rect = {
                    .bounds = {tabRect.x, tabRect.y, tabRect.width, tabRect.height - 1.f},
                    .cornerRadius = {6.f, 6.f, 0.f, 0.f},
                };
                ctx.add_draw_command(tabCmd, &tabBarRect);
            }

            const rect titleClip{
                tabRect.x + 10.f,
                tabRect.y,
                max(0.f, tabRect.width - (closable ? 30.f : 16.f)),
                tabRect.height,
            };

            ctx.draw_text({tabRect.x + 10.f, tabRect.y + (tabRect.height - 14.f) * 0.5f},
                title,
                isActive ? t.text : (hoveredTab ? t.text : t.textDisabled),
                {},
                0,
                &titleClip);

            if (ctx.mouse_clicked_this_frame(mouse_key::left) && ctx.pressed_id() == tabHitId)
            {
                node.activeTab = i;
                m_draggingTab = tabId;
                m_draggingTabOriginLeaf = nodeHandle;
                m_dragStartPos = ctx.mouse_position();
            }

            if (closable)
            {
                if (hoveredClose)
                {
                    draw_command closeBg{};
                    closeBg.kind = draw_command_kind::rect;
                    closeBg.fill = {1.f, 1.f, 1.f, 0.12f};
                    closeBg.rect = {.bounds = closeRect, .cornerRadius = vec4::splat(3.f)};
                    ctx.add_draw_command(closeBg, &tabRect);
                }

                const f32 cx = closeRect.x + closeRect.width * 0.5f;
                const f32 cy = closeRect.y + closeRect.height * 0.5f;
                constexpr f32 half = 3.5f;
                const color xCol = hoveredClose ? t.text : t.textDisabled;
                ctx.draw_line({cx - half, cy - half}, {cx + half, cy + half}, xCol, 1.4f, &tabRect);
                ctx.draw_line({cx + half, cy - half}, {cx - half, cy + half}, xCol, 1.4f, &tabRect);

                if (ctx.was_clicked(closeHitId))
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

        if ((m_draggingTab || m_draggingFloating) &&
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
        const layout_id activeDrag = m_draggingTab ? m_draggingTab : m_draggingFloating;
        if (activeDrag)
        {
            const vec2 mp = ctx.mouse_position();
            const bool draggedFar =
                m_draggingTab && (std::abs(mp.x - m_dragStartPos.x) > 28.f || std::abs(mp.y - m_dragStartPos.y) > 28.f);
            const dock_node* const originNode = get_node(m_draggingTabOriginLeaf);
            const bool samePlaceDrop = m_hoveredDropLeaf == m_draggingTabOriginLeaf &&
                (m_hoveredDropZone == dock_zone::center || (originNode && originNode->tabs.size() <= 1));
            const bool wouldUndock = m_draggingTab && draggedFar &&
                (!m_hoveredDropLeaf || m_hoveredDropZone == dock_zone::none || samePlaceDrop);

            if (!wouldUndock)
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
                    ctx.add_layer_draw_command(previewCmd, draw_layer::overlay);

                    if (m_draggingTab && ctx.mouse_released_this_frame(mouse_key::left))
                    {
                        move_panel(m_draggingTab, m_hoveredDropLeaf, m_hoveredDropZone);
                        m_draggingTab = {};
                        m_draggingTabOriginLeaf = {};
                    }
                }
            }
            else
            {
                constexpr f32 defaultW = 480.f;
                constexpr f32 defaultH = 360.f;
                const rect floatRect{mp.x - defaultW * 0.5f, mp.y - 12.f, defaultW, defaultH};

                const theme& t = ctx.get_theme();
                draw_command previewCmd{};
                previewCmd.kind = draw_command_kind::rect;
                previewCmd.fill = {t.panelBg.r, t.panelBg.g, t.panelBg.b, 0.55f};
                previewCmd.rect = {
                    .bounds = floatRect,
                    .cornerRadius = vec4::splat(6.f),
                    .borderColor = t.accent,
                    .borderWidth = 2.f,
                };
                ctx.add_layer_draw_command(previewCmd, draw_layer::overlay);

                if (ctx.mouse_released_this_frame(mouse_key::left))
                {
                    undock_panel(m_draggingTab, floatRect);
                    m_draggingTab = {};
                    m_draggingTabOriginLeaf = {};
                }
            }

            if (m_draggingTab && !ctx.mouse_down_this_frame(mouse_key::left))
            {
                m_draggingTab = {};
                m_draggingTabOriginLeaf = {};
            }
        }
    }

    void dock_space::set_panel_info(layout_id panelId, hashed_string_view title, bool closable)
    {
        m_panels[panelId] = {title, closable};
    }

    void dock_space::save_layout(string_builder& out) const
    {
        constexpr u32 layout_version = 4;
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
        for (const auto& fp : m_floatingPanels)
        {
            out.format("F {} {:.1f} {:.1f} {:.1f} {:.1f}\n",
                fp.panelId.value,
                fp.bounds.x,
                fp.bounds.y,
                fp.bounds.width,
                fp.bounds.height);
        }
        for (const auto& [panelId, r] : m_lastFloatingBounds)
        {
            out.format("L {} {:.1f} {:.1f} {:.1f} {:.1f}\n", panelId.value, r.x, r.y, r.width, r.height);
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
            if (ec != std::errc{} || ptr != tok.data() + tok.size() || !(v == v) || v > 1e30 || v < -1e30)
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
        if (!parseU32(version) || (version != 2 && version != 3 && version != 4) || !parseU32(rootVal) ||
            !parseU32(nodeCount) || nodeCount == 0 || nodeCount > 1024)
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

        const u32 loadedCount = loaded.size32();
        for (const dock_node& n : loaded)
        {
            if (n.parent.value > loadedCount || n.childA.value > loadedCount || n.childB.value > loadedCount)
            {
                return false;
            }
        }

        if (rootVal > 0)
        {
            dynamic_array<u8> visited;
            visited.resize(loadedCount, 0u);
            dynamic_array<u32> stack;
            stack.push_back(rootVal);

            while (!stack.empty())
            {
                const u32 idx = stack.back();
                stack.pop_back();

                if (idx == 0 || idx > loadedCount)
                {
                    return false;
                }

                if (visited[idx - 1])
                {
                    return false;
                }
                visited[idx - 1] = 1u;

                const dock_node& n = loaded[idx - 1];
                if (!n.alive)
                {
                    return false;
                }
                if (n.childA.value != 0)
                {
                    stack.push_back(n.childA.value);
                }
                if (n.childB.value != 0)
                {
                    stack.push_back(n.childB.value);
                }
            }
        }

        dynamic_array<floating_panel> loadedFloating;
        flat_hash_map<layout_id, rect> loadedLastFloating;
        while (version >= 3)
        {
            const string_view tag = nextToken(data);
            if (tag.empty())
            {
                break;
            }
            if (tag != "F" && (version < 4 || tag != "L"))
            {
                return false;
            }
            u32 panelVal = 0;
            rect r{};
            if (!parseU32(panelVal) || !parseF32(r.x) || !parseF32(r.y) || !parseF32(r.width) || !parseF32(r.height))
            {
                return false;
            }
            if (tag == "F")
            {
                loadedFloating.push_back({layout_id{panelVal}, r});
            }
            else
            {
                loadedLastFloating[layout_id{panelVal}] = r;
            }
        }

        m_nodes = std::move(loaded);
        m_floatingPanels = std::move(loadedFloating);
        m_lastFloatingBounds = std::move(loadedLastFloating);
        m_root = h32<dock_node>{rootVal};
        m_draggingSplitter = {};
        m_draggingTab = {};
        m_draggingTabOriginLeaf = {};
        m_draggingFloating = {};
        m_resizingFloating = {};
        m_externalDockPanel = {};
        m_externalDockLeaf = {};
        m_externalDockZone = dock_zone::none;
        m_externalDockHoverTime = 0.f;
        return true;
    }
}
