#include <oblo/ui/ui.hpp>

#include <oblo/ui/embedded/Archivo-Regular.ttf.h>
#include <oblo/ui/font.hpp>
#include <oblo/ui/layout_impl.hpp>
#include <oblo/ui/texture_storage.hpp>

#include <oblo/core/algorithm/fill.hpp>
#include <oblo/core/dynamic_array.hpp>
#include <oblo/core/flat_hash_map.hpp>
#include <oblo/core/handle_flat_pool_map.hpp>
#include <oblo/core/utility.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>

namespace oblo::ui
{
    namespace
    {
        constexpr u32 glyph_atlas_resolution = 2048;

        font_state resolve_font(const context& ctx, font_id id, u16 size)
        {
            const font_state current = ctx.get_current_font();
            return {
                .font = id ? id : current.font,
                .fontSize = size ? size : current.fontSize,
            };
        }

        hashed_string_view truncate_to_width(
            context& ctx, string_builder& out, string_view full, font_state font, f32 maxWidth)
        {
            if (measure_text_width(ctx.get_layout(), full, font.font, font.fontSize) <= maxWidth)
            {
                return hashed_string_view{full};
            }

            usize bestLen = 0;

            for (usize len = 1; len < full.size(); ++len)
            {
                out.clear();
                out.append(full.substr(0, len)).append("...");

                if (measure_text_width(ctx.get_layout(), out.c_str(), font.font, font.fontSize) > maxWidth)
                {
                    break;
                }

                bestLen = len;
            }

            out.clear();
            out.append(full.substr(0, bestLen)).append("...");

            return out.as<hashed_string_view>();
        }

        void emit_line(dynamic_array<draw_command>& out, vec2 p0, vec2 p1, color c, f32 thickness)
        {
            draw_command cmd{};
            cmd.kind = draw_command_kind::line;
            cmd.fill = c;
            cmd.line = {
                .p0 = p0,
                .p1 = p1,
                .thickness = thickness,
            };
            out.push_back(cmd);
        }

        void draw_chevron_down_icon(const icon_draw_context& drawCtx, dynamic_array<draw_command>& out)
        {
            const rect& r = drawCtx.bounds;
            const vec2 center{r.x + r.width * 0.5f, r.y + r.height * 0.5f};
            const f32 hs = drawCtx.halfSize;
            const vec2 p0{center.x - hs, center.y - hs * 0.45f};
            const vec2 p1{center.x, center.y + hs * 0.55f};
            const vec2 p2{center.x + hs, center.y - hs * 0.45f};
            emit_line(out, p0, p1, drawCtx.color, drawCtx.thickness);
            emit_line(out, p1, p2, drawCtx.color, drawCtx.thickness);
        }

        void draw_chevron_right_icon(const icon_draw_context& drawCtx, dynamic_array<draw_command>& out)
        {
            const rect& r = drawCtx.bounds;
            const vec2 center{r.x + r.width * 0.5f, r.y + r.height * 0.5f};
            const f32 hs = drawCtx.halfSize;
            const vec2 p0{center.x - hs * 0.45f, center.y - hs};
            const vec2 p1{center.x + hs * 0.55f, center.y};
            const vec2 p2{center.x - hs * 0.45f, center.y + hs};
            emit_line(out, p0, p1, drawCtx.color, drawCtx.thickness);
            emit_line(out, p1, p2, drawCtx.color, drawCtx.thickness);
        }

        void draw_checkmark_icon(const icon_draw_context& drawCtx, dynamic_array<draw_command>& out)
        {
            const rect& r = drawCtx.bounds;
            const f32 s = min(r.width, r.height);
            const f32 x = r.x + (r.width - s) * 0.5f;
            const f32 y = r.y + (r.height - s) * 0.5f;
            emit_line(out,
                {x + s * 0.22f, y + s * 0.52f},
                {x + s * 0.42f, y + s * 0.72f},
                drawCtx.color,
                drawCtx.thickness);
            emit_line(out,
                {x + s * 0.42f, y + s * 0.72f},
                {x + s * 0.78f, y + s * 0.28f},
                drawCtx.color,
                drawCtx.thickness);
        }

        void draw_cross_icon(const icon_draw_context& drawCtx, dynamic_array<draw_command>& out)
        {
            const rect& r = drawCtx.bounds;
            const vec2 center{r.x + r.width * 0.5f, r.y + r.height * 0.5f};
            const f32 hs = drawCtx.halfSize;
            emit_line(out,
                {center.x - hs, center.y - hs},
                {center.x + hs, center.y + hs},
                drawCtx.color,
                drawCtx.thickness);
            emit_line(out,
                {center.x + hs, center.y - hs},
                {center.x - hs, center.y + hs},
                drawCtx.color,
                drawCtx.thickness);
        }
    }

    struct text_input_state
    {
        struct snapshot
        {
            dynamic_array<char> text;
            u32 cursor{0};
        };

        u32 cursor{0};
        f32 blinkTimer{0.f};
        f32 scrollX{0.f};
        bool focused{false};
        bool selectAll{false};
        dynamic_array<snapshot> undoStack;
        dynamic_array<snapshot> redoStack;
    };

    struct drag_edit_state
    {
        layout_id id{};
        char buffer[64]{};
        u32 length{};
    };

    struct table_column
    {
        hashed_string_view label;
        f32 widthWeight{1.f};
        f32 fixedWidth{0.f};
    };

    struct table_state
    {
        layout_id id{};
        dynamic_array<table_column> columns;
        u32 currentRow{0};
        i32 currentCol{-1};
        bool rowOpen{false};
        bool cellOpen{false};
    };

    struct layered_draw_command
    {
        draw_command cmd;
        rect clipRect;
        z_order zOrder;
        u32 order{};
        bool hasClipRect;
    };

    struct keyboard_key_set
    {
        static constexpr usize KeyCount = static_cast<usize>(keyboard_key::enum_max);
        static constexpr usize WordCount = (KeyCount + 63) / 64;
        u64 words[WordCount]{};

        void set(keyboard_key key) noexcept
        {
            const usize i = static_cast<usize>(key);
            if (i < KeyCount)
            {
                words[i / 64] |= u64{1} << (i % 64);
            }
        }

        void unset(keyboard_key key) noexcept
        {
            const usize i = static_cast<usize>(key);
            if (i < KeyCount)
            {
                words[i / 64] &= ~(u64{1} << (i % 64));
            }
        }

        bool contains(keyboard_key key) const noexcept
        {
            const usize i = static_cast<usize>(key);
            return i < KeyCount && (words[i / 64] & (u64{1} << (i % 64))) != 0;
        }
    };

    struct viewport_state
    {
        layout_state* layout{};
        vec2 mousePosition{};
        vec2 previousMousePosition{};
        vec2 mouseDelta{};
        vec2 mouseWheel{};
        vec2 mouseClickPosition[u32(mouse_key::enum_max)]{};
        flags<mouse_key> mouseDown{};
        flags<mouse_key> clickedThisFrame{};
        flags<mouse_key> releasedThisFrame{};
        keyboard_key_set keysDown{};
        keyboard_key_set keysPressedThisFrame{};
        layout_id hoveredId{};
        layout_id tooltipCandidate{};
        f32 tooltipHoverTime{};
        layout_id pressedId{};
        layout_id rightPressedId{};
        layout_id activeId{};
        layout_id rightActiveId{};
        layout_id releasedActiveId[u32(mouse_key::enum_max)]{};
        layout_id itemClickedThisFrame[u32(mouse_key::enum_max)]{};
        layout_id itemDoubleClickedThisFrame{};
        layout_id lastClickedId{};
        f32 timeSinceLastClick{10.f};
        dynamic_array<u32> idStack;
        dynamic_array<u32> textInputCodepoints;
        dynamic_array<draw_command> drawCommands;
        dynamic_array<layered_draw_command> customDrawCommands;
        dynamic_array<layered_draw_command> pendingDrawCommands;
        dynamic_array<draw_command> iconDrawCommands;
        flat_hash_map<layout_id, bool> popupOpenedThisFrame;
        flat_hash_map<layout_id, layout_id> submenuOwners;
        flat_hash_map<layout_id, layout_id> prevSubmenuOwners;
        dynamic_array<layout_id> popupStack;
        dynamic_array<table_state> tableStack;
        cursor_shape requestedCursor{cursor_shape::arrow};
        u32 disabledDepth{};
        f32 dtSeconds{};
        f32 dpiScale{1.f};
        bool hasPreviousMousePosition{};
        bool wantCaptureKeyboard{};
    };

    struct drag_drop_state
    {
        layout_id sourceId{};
        hashed_string_view type{};
        dynamic_array<byte> data;
        bool active{};
        bool delivered{};
    };

    struct context::impl
    {
        viewport_state mainViewport{};
        viewport_state* vp{&mainViewport};
        viewport_id activeViewportId{};
        h32_flat_pool_dense_map<viewport, unique_ptr<viewport_state>> viewports;
        h32_flat_pool_dense_map<icon, icon_draw_fn> icons;
        builtin_icons builtinIcons{};
        texture_storage textureStorage{};
        layout_id colorPickerId{};
        f32 colorPickerHue{};
        drag_edit_state dragEdit{};
        dynamic_array<font_state> fontStack;
        flat_hash_map<layout_id, vec2> scrollOffsets;
        flat_hash_map<layout_id, bool> openPopups;
        flat_hash_map<layout_id, bool> openTrees;
        flat_hash_map<layout_id, text_input_state> textInputs;
        drag_drop_state dragDrop{};
        clipboard_callbacks clipboard{};

        viewport_state* find_viewport(viewport_id id)
        {
            if (!id)
            {
                return &mainViewport;
            }
            auto* const ptr = viewports.try_find(id);
            return ptr ? ptr->get() : nullptr;
        }

        const viewport_state* find_viewport(viewport_id id) const
        {
            if (!id)
            {
                return &mainViewport;
            }
            const auto* const ptr = viewports.try_find(id);
            return ptr ? ptr->get() : nullptr;
        }

        bool tooltip_ready(layout_id targetId, f32 delay = 0.4f)
        {
            if (vp->hoveredId != targetId)
            {
                if (vp->tooltipCandidate == targetId)
                {
                    vp->tooltipCandidate = layout_id{};
                    vp->tooltipHoverTime = 0.f;
                }
                return false;
            }

            if (vp->tooltipCandidate != targetId)
            {
                vp->tooltipCandidate = targetId;
                vp->tooltipHoverTime = 0.f;
                return false;
            }

            vp->tooltipHoverTime += vp->dtSeconds;
            return vp->tooltipHoverTime >= delay;
        }

        void mark_popup_opened(layout_id id)
        {
            vp->popupOpenedThisFrame[id] = true;
        }

        bool popup_opened_this_frame(layout_id id) const
        {
            return vp->popupOpenedThisFrame.contains(id);
        }

        void set_submenu_owner(layout_id popupId, layout_id ownerId)
        {
            vp->submenuOwners[popupId] = ownerId;
        }

        void push_popup(layout_id id)
        {
            vp->popupStack.push_back(id);
        }

        void pop_popup()
        {
            OBLO_ASSERT(!vp->popupStack.empty());
            vp->popupStack.pop_back();
        }

        layout_id current_popup() const
        {
            return vp->popupStack.empty() ? layout_id{} : vp->popupStack.back();
        }

        bool is_inside_submenu(layout_id ownerId, vec2 p) const
        {
            for (const auto& [popupId, owner] : vp->prevSubmenuOwners)
            {
                if (owner == ownerId)
                {
                    if (const rect* const r = ui::get_rect(*vp->layout, popupId); r && r->contains(p))
                    {
                        return true;
                    }
                }
            }

            return false;
        }
    };

    struct context_access
    {
        static context::impl& get(context& ctx)
        {
            return *ctx.m_impl;
        }

        static const context::impl& get(const context& ctx)
        {
            return *ctx.m_impl;
        }

        static void begin_viewport_frame_impl(context::impl& state,
            viewport_state& vp,
            const theme& currentTheme,
            span<const input_event> events,
            time dt,
            vec2 layoutSize,
            f32 dpiScale,
            bool clearTextureCommands);

        static void end_viewport_frame_impl(context::impl& state, viewport_state& vp, bool flushDragDrop);
    };

    context::context() : m_impl{allocate_unique<impl>()} {}

    context::~context()
    {
        shutdown();
    }

    bool context::init()
    {
        if (!m_impl)
        {
            m_impl = allocate_unique<impl>();
        }

        m_impl->mainViewport.layout = create_state();

        if (m_impl->mainViewport.layout)
        {
            const expected<font_id> defaultFont =
                load_font_from_memory(*m_impl->mainViewport.layout, as_bytes(span{Archivo_Regular_ttf}));

            if (!defaultFont)
            {
                destroy_state(m_impl->mainViewport.layout);
                m_impl->mainViewport.layout = nullptr;
                return false;
            }

            constexpr u16 defaultFontSize = 14;
            push_font(*defaultFont, defaultFontSize);
        }

        // Link the font cache to our texture storage so glyphs get rasterized into atlas
        // textures, and pick a default atlas resolution.
        m_impl->mainViewport.layout->fonts->textures = &m_impl->textureStorage;
        m_impl->mainViewport.layout->fonts->textureAtlasResolution = glyph_atlas_resolution;
        m_impl->vp = &m_impl->mainViewport;
        m_impl->activeViewportId = {};
        m_activeLayout = m_impl->mainViewport.layout;
        m_idSeed = 0u;

        m_impl->icons.clear();
        m_impl->builtinIcons = {
            .chevronRight = register_icon(draw_chevron_right_icon),
            .chevronDown = register_icon(draw_chevron_down_icon),
            .checkmark = register_icon(draw_checkmark_icon),
            .cross = register_icon(draw_cross_icon),
        };

        return m_impl->mainViewport.layout != nullptr;
    }

    void context::shutdown()
    {
        if (!m_impl)
        {
            return;
        }

        for (auto& vpPtr : m_impl->viewports.values())
        {
            if (vpPtr && vpPtr->layout)
            {
                destroy_state(vpPtr->layout);
                vpPtr->layout = nullptr;
            }
        }
        m_impl->viewports.clear();

        if (m_impl->mainViewport.layout)
        {
            destroy_state(m_impl->mainViewport.layout);
            m_impl->mainViewport.layout = nullptr;
        }

        m_impl->vp = &m_impl->mainViewport;
        m_impl->activeViewportId = {};
        m_activeLayout = nullptr;
        m_idSeed = 0u;
    }

    viewport_id context::create_viewport()
    {
        OBLO_ASSERT(m_impl->mainViewport.layout && m_impl->mainViewport.layout->fonts);
        auto vp = allocate_unique<viewport_state>();
        vp->layout = create_state_with_shared_fonts(*m_impl->mainViewport.layout->fonts);
        if (!vp->layout)
        {
            return {};
        }
        auto [it, id] = m_impl->viewports.emplace(std::move(vp));
        return id;
    }

    void context::destroy_viewport(viewport_id vp)
    {
        if (!vp)
        {
            return;
        }

        if (auto* const ptr = m_impl->viewports.try_find(vp))
        {
            if (m_impl->vp == ptr->get())
            {
                m_impl->vp = &m_impl->mainViewport;
                m_impl->activeViewportId = {};
                m_activeLayout = m_impl->mainViewport.layout;
                m_idSeed = m_impl->mainViewport.idStack.empty() ? 0u : m_impl->mainViewport.idStack.back();
            }
            if (*ptr && (*ptr)->layout)
            {
                destroy_state((*ptr)->layout);
                (*ptr)->layout = nullptr;
            }
            m_impl->viewports.erase(vp);
        }
    }

    void context::set_active_viewport(viewport_id vp)
    {
        viewport_state* const target = m_impl->find_viewport(vp);
        OBLO_ASSERT(target != nullptr);
        if (target)
        {
            m_impl->vp = target;
            m_impl->activeViewportId = vp;
            m_activeLayout = target->layout;
            m_idSeed = target->idStack.empty() ? 0u : target->idStack.back();
        }
    }

    viewport_id context::active_viewport() const
    {
        return m_impl->activeViewportId;
    }

    f32 context::dpi_scale() const
    {
        return m_impl->vp->dpiScale;
    }

    f32 context::dpi_scale(viewport_id vp) const
    {
        const viewport_state* const target = m_impl->find_viewport(vp);
        return target ? target->dpiScale : 1.f;
    }

    cursor_shape context::requested_cursor() const
    {
        return m_impl->vp->requestedCursor;
    }

    cursor_shape context::requested_cursor(viewport_id vp) const
    {
        const viewport_state* const target = m_impl->find_viewport(vp);
        return target ? target->requestedCursor : cursor_shape::arrow;
    }

    void context::focus_text_input(layout_id id, bool selectAll)
    {
        for (auto& [otherId, st] : m_impl->textInputs)
        {
            if (otherId != id)
            {
                st.focused = false;
                st.selectAll = false;
            }
        }
        auto& st = m_impl->textInputs[id];
        st.focused = true;
        st.selectAll = selectAll;
        st.cursor = ~u32{};
        st.blinkTimer = 0.f;
    }

    bool context::is_text_input_focused(layout_id id) const
    {
        const auto it = m_impl->textInputs.find(id);
        return it != m_impl->textInputs.end() && it->second.focused;
    }

    bool context::is_any_popup_open() const
    {
        return !m_impl->openPopups.empty();
    }

    bool context::is_popup_open(layout_id id) const
    {
        const auto it = m_impl->openPopups.find(id);
        if (it != m_impl->openPopups.end() && it->second)
        {
            return true;
        }
        return ui::is_popup_open(*m_impl->vp->layout, id);
    }

    void context::set_popup_open(layout_id id, bool state)
    {
        if (state)
        {
            m_impl->openPopups[id] = true;
        }
        else
        {
            m_impl->openPopups.erase(id);
        }
        ui::set_popup_open(*m_impl->vp->layout, id, state);
    }

    void context::add_fallback_font(font_id primary, font_id fallback)
    {
        ui::add_fallback_font(*m_impl->mainViewport.layout, primary, fallback);
    }

    icon_id context::register_icon(icon_draw_fn fn)
    {
        auto [it, id] = m_impl->icons.emplace(fn);
        return id;
    }

    void context::unregister_icon(icon_id id)
    {
        m_impl->icons.erase(id);
    }

    const builtin_icons& context::get_builtin_icons() const
    {
        return m_impl->builtinIcons;
    }

    const vec2& context::mouse_position() const
    {
        return m_impl->vp->mousePosition;
    }

    const vec2& context::mouse_delta() const
    {
        return m_impl->vp->mouseDelta;
    }

    const vec2& context::mouse_wheel() const
    {
        return m_impl->vp->mouseWheel;
    }

    layout_id context::hovered_id() const
    {
        return m_impl->vp->hoveredId;
    }

    layout_id context::active_id() const
    {
        return m_impl->vp->activeId;
    }

    layout_id context::pressed_id() const
    {
        return m_impl->vp->pressedId;
    }

    layout_id context::right_pressed_id() const
    {
        return m_impl->vp->rightPressedId;
    }

    void context::consume_mouse_wheel()
    {
        m_impl->vp->mouseWheel = {};
    }

    bool context::is_hovered_or_descendant(layout_id id) const
    {
        return m_impl->vp->layout && ui::is_ancestor_or_self(*m_impl->vp->layout, id, m_impl->vp->hoveredId);
    }

    bool context::is_current_container_hovered() const
    {
        return m_impl->vp->layout && is_hovered_or_descendant(ui::get_current_container_id(*m_impl->vp->layout));
    }

    bool context::was_clicked_in(layout_id containerId, mouse_key key) const
    {
        if (!m_impl->vp->layout || !mouse_released_this_frame(key))
        {
            return false;
        }
        const layout_id pressId = m_impl->vp->releasedActiveId[u32(key)];
        return ui::is_ancestor_or_self(*m_impl->vp->layout, containerId, pressId) &&
            ui::is_ancestor_or_self(*m_impl->vp->layout, containerId, m_impl->vp->hoveredId);
    }

    bool context::was_clicked_in_current_container(mouse_key key) const
    {
        return m_impl->vp->layout && was_clicked_in(ui::get_current_container_id(*m_impl->vp->layout), key);
    }

    bool context::key_down(keyboard_key key) const
    {
        return m_impl->vp->keysDown.contains(key);
    }

    bool context::primary_mod_down() const
    {
#ifdef __APPLE__
        return key_down(keyboard_key::left_super) || key_down(keyboard_key::right_super);
#else
        return key_down(keyboard_key::left_ctrl) || key_down(keyboard_key::right_ctrl);
#endif
    }

    bool context::key_pressed_this_frame(keyboard_key key) const
    {
        return m_impl->vp->keysPressedThisFrame.contains(key);
    }

    bool context::mouse_clicked_this_frame(mouse_key key) const
    {
        return m_impl->vp->clickedThisFrame.contains(key);
    }

    const vec2& context::mouse_click_position(mouse_key key) const
    {
        return m_impl->vp->mouseClickPosition[u32(key)];
    }

    bool context::mouse_released_this_frame(mouse_key key) const
    {
        return m_impl->vp->releasedThisFrame.contains(key);
    }

    bool context::mouse_down_this_frame(mouse_key key) const
    {
        return m_impl->vp->mouseDown.contains(key);
    }

    void context::push_font(font_id font, u16 fontSize)
    {
        m_impl->fontStack.emplace_back(font, fontSize);
    }

    void context::pop_font()
    {
        m_impl->fontStack.pop_back();
    }

    font_state context::get_current_font() const
    {
        return m_impl->fontStack.empty() ? font_state{} : m_impl->fontStack.back();
    }

    f32 context::dt_seconds() const
    {
        return m_impl->vp->dtSeconds;
    }

    span<const u32> context::text_input_codepoints() const
    {
        return m_impl->vp->textInputCodepoints;
    }

    void context::set_cursor(cursor_shape cursor)
    {
        m_impl->vp->requestedCursor = cursor;
    }

    void context::set_clipboard_callbacks(const clipboard_callbacks& cb)
    {
        m_impl->clipboard = cb;
    }

    string_view context::get_clipboard_text() const
    {
        return m_impl->clipboard.get ? m_impl->clipboard.get(m_impl->clipboard.user) : string_view{};
    }

    void context::set_clipboard_text(string_view text) const
    {
        if (m_impl->clipboard.set)
        {
            m_impl->clipboard.set(m_impl->clipboard.user, text);
        }
    }

    bool context::want_capture_mouse() const
    {
        return bool(m_impl->vp->hoveredId) || bool(m_impl->vp->activeId);
    }

    bool context::want_capture_keyboard() const
    {
        return m_impl->vp->wantCaptureKeyboard;
    }

    void context::set_want_capture_keyboard(bool capture)
    {
        m_impl->vp->wantCaptureKeyboard = capture;
    }

    bool context::is_dragging() const
    {
        return m_impl->dragDrop.active;
    }

    hashed_string_view context::drag_drop_type() const
    {
        return m_impl->dragDrop.active ? m_impl->dragDrop.type : hashed_string_view{};
    }

    bool context::is_disabled() const
    {
        return m_impl->vp->disabledDepth > 0;
    }

    void context::begin_disabled(bool disabled)
    {
        if (disabled)
        {
            ++m_impl->vp->disabledDepth;
        }
    }

    void context::end_disabled(bool disabled)
    {
        if (disabled && m_impl->vp->disabledDepth > 0)
        {
            --m_impl->vp->disabledDepth;
        }
    }

    namespace
    {
        void transform_rect_around(rect& r, vec2 origin, f32 s)
        {
            r.x = origin.x + (r.x - origin.x) * s;
            r.y = origin.y + (r.y - origin.y) * s;
            r.width *= s;
            r.height *= s;
        }

        void transform_point_around(vec2& p, vec2 origin, f32 s)
        {
            p.x = origin.x + (p.x - origin.x) * s;
            p.y = origin.y + (p.y - origin.y) * s;
        }

        void transform_draw_command_around(draw_command& cmd, vec2 origin, f32 s)
        {
            switch (cmd.kind)
            {
            case draw_command_kind::rect:
            case draw_command_kind::gradient_rect_h:
            case draw_command_kind::gradient_rect_v:
                transform_rect_around(cmd.rect.bounds, origin, s);
                cmd.rect.cornerRadius = cmd.rect.cornerRadius * s;
                cmd.rect.borderWidth *= s;
                break;

            case draw_command_kind::textured_rect:
                transform_rect_around(cmd.texturedRect.bounds, origin, s);
                break;

            case draw_command_kind::line:
                transform_point_around(cmd.line.p0, origin, s);
                transform_point_around(cmd.line.p1, origin, s);
                cmd.line.thickness *= s;
                break;

            case draw_command_kind::cubic_bezier:
                transform_point_around(cmd.cubicBezier.p0, origin, s);
                transform_point_around(cmd.cubicBezier.p1, origin, s);
                transform_point_around(cmd.cubicBezier.p2, origin, s);
                transform_point_around(cmd.cubicBezier.p3, origin, s);
                cmd.cubicBezier.thickness *= s;
                break;

            case draw_command_kind::triangle:
                transform_point_around(cmd.triangle.p0, origin, s);
                transform_point_around(cmd.triangle.p1, origin, s);
                transform_point_around(cmd.triangle.p2, origin, s);
                break;

            case draw_command_kind::clip:
                transform_rect_around(cmd.clip.bounds, origin, s);
                break;
            }
        }

        void scale_draw_command(draw_command& cmd, f32 s)
        {
            switch (cmd.kind)
            {
            case draw_command_kind::rect:
            case draw_command_kind::gradient_rect_h:
            case draw_command_kind::gradient_rect_v:
                cmd.rect.bounds.x *= s;
                cmd.rect.bounds.y *= s;
                cmd.rect.bounds.width *= s;
                cmd.rect.bounds.height *= s;
                cmd.rect.cornerRadius = cmd.rect.cornerRadius * s;
                cmd.rect.borderWidth *= s;
                break;

            case draw_command_kind::textured_rect:
                cmd.texturedRect.bounds.x *= s;
                cmd.texturedRect.bounds.y *= s;
                cmd.texturedRect.bounds.width *= s;
                cmd.texturedRect.bounds.height *= s;
                break;

            case draw_command_kind::line:
                cmd.line.p0 = cmd.line.p0 * s;
                cmd.line.p1 = cmd.line.p1 * s;
                cmd.line.thickness *= s;
                break;

            case draw_command_kind::cubic_bezier:
                cmd.cubicBezier.p0 = cmd.cubicBezier.p0 * s;
                cmd.cubicBezier.p1 = cmd.cubicBezier.p1 * s;
                cmd.cubicBezier.p2 = cmd.cubicBezier.p2 * s;
                cmd.cubicBezier.p3 = cmd.cubicBezier.p3 * s;
                cmd.cubicBezier.thickness *= s;
                break;

            case draw_command_kind::triangle:
                cmd.triangle.p0 = cmd.triangle.p0 * s;
                cmd.triangle.p1 = cmd.triangle.p1 * s;
                cmd.triangle.p2 = cmd.triangle.p2 * s;
                break;

            case draw_command_kind::clip:
                cmd.clip.bounds.x *= s;
                cmd.clip.bounds.y *= s;
                cmd.clip.bounds.width *= s;
                cmd.clip.bounds.height *= s;
                break;
            }
        }
    }

    void context::push_id(hashed_string_view str)
    {
        const u32 id = make_id(str).value;
        m_impl->vp->idStack.push_back(id);
        m_idSeed = id;
    }

    void context::push_transform(vec2 origin, f32 scale)
    {
        OBLO_ASSERT(m_impl->vp->layout);
        auto& l = *m_impl->vp->layout;
        if (l.transforms.empty())
        {
            l.transforms.push_back(transform_2d{});
            l.transformStack.push_back(0u);
        }
        const u32 newIdx = l.transforms.size32();
        l.transforms.push_back(transform_2d{.origin = origin, .scale = scale});
        l.transformStack.push_back(newIdx);
    }

    void context::pop_transform()
    {
        OBLO_ASSERT(m_impl->vp->layout);
        auto& l = *m_impl->vp->layout;
        if (l.transformStack.size() > 1)
        {
            l.transformStack.pop_back();
        }
    }

    void context::push_id(u32 v)
    {
        const u32 id = make_id(v).value;
        m_impl->vp->idStack.push_back(id);
        m_idSeed = id;
    }

    void context::push_id(u64 v)
    {
        const u32 id = make_id(v).value;
        m_impl->vp->idStack.push_back(id);
        m_idSeed = id;
    }

    void context::pop_id()
    {
        OBLO_ASSERT(!m_impl->vp->idStack.empty());
        if (!m_impl->vp->idStack.empty())
        {
            m_impl->vp->idStack.pop_back();
            m_idSeed = m_impl->vp->idStack.empty() ? 0u : m_impl->vp->idStack.back();
        }
    }

    void context_access::begin_viewport_frame_impl(context::impl& state,
        viewport_state& vp,
        const theme& currentTheme,
        span<const input_event> events,
        time dt,
        vec2 layoutSize,
        f32 dpiScale,
        bool clearTextureCommands)
    {
        vp.dpiScale = dpiScale > 0.25f ? dpiScale : 1.f;
        vp.idStack.clear();
        vp.textInputCodepoints.clear();
        vp.requestedCursor = cursor_shape::arrow;
        vp.wantCaptureKeyboard = false;
        vp.disabledDepth = 0;
        vp.tableStack.clear();
        fill(std::begin(vp.itemClickedThisFrame), std::end(vp.itemClickedThisFrame), {});
        vp.itemDoubleClickedThisFrame = {};
        vp.timeSinceLastClick += to_f32_seconds(dt);

        vp.clickedThisFrame = {};
        vp.releasedThisFrame = {};
        vp.keysPressedThisFrame = {};

        vp.popupOpenedThisFrame.clear();
        vp.popupStack.clear();
        std::swap(vp.prevSubmenuOwners, vp.submenuOwners);
        vp.submenuOwners.clear();
        vp.mouseWheel = {};
        vp.customDrawCommands.clear();
        vp.dtSeconds = to_f32_seconds(dt);

        if (!vp.hasPreviousMousePosition)
        {
            vp.previousMousePosition = vp.mousePosition;
        }

        const vec2 startMousePos = vp.mousePosition;

        const f32 invDpi = 1.f / vp.dpiScale;

        for (const auto& e : events)
        {
            switch (e.kind)
            {
            case input_event_kind::mouse_move:
                vp.mousePosition = {e.mouseMove.x * invDpi, e.mouseMove.y * invDpi};
                if (!vp.hasPreviousMousePosition)
                {
                    vp.previousMousePosition = vp.mousePosition;
                    vp.hasPreviousMousePosition = true;
                }
                break;

            case input_event_kind::mouse_press:
                vp.mouseDown.set(e.mousePress.key);
                vp.clickedThisFrame.set(e.mousePress.key);
                vp.mouseClickPosition[u32(e.mousePress.key)] = {e.mousePress.x * invDpi, e.mousePress.y * invDpi};
                vp.mousePosition = {e.mousePress.x * invDpi, e.mousePress.y * invDpi};
                if (!vp.hasPreviousMousePosition)
                {
                    vp.previousMousePosition = vp.mousePosition;
                    vp.hasPreviousMousePosition = true;
                }
                break;

            case input_event_kind::mouse_release:
                vp.mouseDown.unset(e.mouseRelease.key);
                vp.releasedThisFrame.set(e.mouseRelease.key);
                vp.mousePosition = {e.mouseRelease.x * invDpi, e.mouseRelease.y * invDpi};
                break;

            case input_event_kind::mouse_wheel:
                vp.mouseWheel.x += e.mouseWheel.deltaX;
                vp.mouseWheel.y += e.mouseWheel.deltaY;
                vp.mousePosition = {e.mouseWheel.x * invDpi, e.mouseWheel.y * invDpi};
                break;

            case input_event_kind::keyboard_press:
                vp.keysDown.set(e.keyboardPress.key);
                vp.keysPressedThisFrame.set(e.keyboardPress.key);
                break;

            case input_event_kind::keyboard_release:
                vp.keysDown.unset(e.keyboardRelease.key);
                break;

            case input_event_kind::text_input:
                if (e.textInput.codepoint != 0)
                {
                    vp.textInputCodepoints.push_back(e.textInput.codepoint);
                }
                break;

            default:
                break;
            }
        }

        vp.mouseDelta = vp.hasPreviousMousePosition ? (vp.mousePosition - startMousePos) : vec2{};
        vp.previousMousePosition = vp.mousePosition;

        if (clearTextureCommands)
        {
            state.textureStorage.begin_frame();
        }

        ui::begin_frame(*vp.layout, dt);
        ui::set_layout_size(*vp.layout, layoutSize);

        // Resolve input once per frame against the previous frame's resolved geometry.
        // hit_test returns the topmost element, so clicks can only hit those.
        vp.hoveredId = ui::hit_test(*vp.layout, vp.mousePosition);
        vp.pressedId = vp.clickedThisFrame.contains(mouse_key::left)
            ? ui::hit_test(*vp.layout, vp.mouseClickPosition[u32(mouse_key::left)])
            : layout_id{};
        vp.rightPressedId = vp.clickedThisFrame.contains(mouse_key::right)
            ? ui::hit_test(*vp.layout, vp.mouseClickPosition[u32(mouse_key::right)])
            : layout_id{};

        for (auto& id : vp.releasedActiveId)
        {
            id = {};
        }

        if (vp.clickedThisFrame.contains(mouse_key::left) && vp.activeId == layout_id{} && vp.pressedId != layout_id{})
        {
            vp.activeId = vp.pressedId;
        }

        if (vp.clickedThisFrame.contains(mouse_key::right) && vp.rightActiveId == layout_id{} &&
            vp.rightPressedId != layout_id{})
        {
            vp.rightActiveId = vp.rightPressedId;
        }

        if (vp.releasedThisFrame.contains(mouse_key::left) && vp.activeId != layout_id{})
        {
            vp.releasedActiveId[u32(mouse_key::left)] = vp.activeId;

            if (vp.hoveredId == vp.activeId)
            {
                vp.itemClickedThisFrame[u32(mouse_key::left)] = vp.activeId;
                if (vp.activeId != layout_id{} && vp.activeId == vp.lastClickedId &&
                    vp.timeSinceLastClick <= currentTheme.doubleClickSeconds)
                {
                    vp.itemDoubleClickedThisFrame = vp.activeId;
                    vp.lastClickedId = {};
                }
                else
                {
                    vp.lastClickedId = vp.activeId;
                    vp.timeSinceLastClick = 0.f;
                }
            }

            vp.activeId = layout_id{};
        }

        if (vp.releasedThisFrame.contains(mouse_key::right) && vp.rightActiveId != layout_id{})
        {
            vp.releasedActiveId[u32(mouse_key::right)] = vp.rightActiveId;

            if (vp.hoveredId == vp.rightActiveId)
            {
                vp.itemClickedThisFrame[u32(mouse_key::right)] = vp.rightActiveId;
            }

            vp.rightActiveId = layout_id{};
        }
    }

    void context_access::end_viewport_frame_impl(context::impl& state, viewport_state& vp, bool flushDragDrop)
    {
        ui::end_frame(*vp.layout);

        vp.drawCommands.clear();
        vp.pendingDrawCommands.clear();

        for (layout_element& e : vp.layout->previousElements)
        {
            const bool hasTransform = e.transformIndex != 0 && e.transformIndex < vp.layout->transforms.size();
            const transform_2d xform = hasTransform ? vp.layout->transforms[e.transformIndex] : transform_2d{};

            const rect elemClipRect = e.clipRect;

            const auto pushCmd = [&](draw_command cmd)
            {
                if (hasTransform)
                {
                    transform_draw_command_around(cmd, xform.origin, xform.scale);
                }

                vp.pendingDrawCommands.push_back({
                    .cmd = cmd,
                    .clipRect = elemClipRect,
                    .zOrder = e.zOrder,
                    .hasClipRect = e.hasClipRect,
                });
            };

            if (e.kind == layout_element_kind::container)
            {
                const color fill = e.get_current_background_color();
                const f32 borderWidth = e.data.container.borderWidth;
                const color borderColor = e.data.container.borderColor;

                if (fill.a <= 0.f && (borderWidth <= 0.f || borderColor.a <= 0.f))
                {
                    if (hasTransform)
                    {
                        transform_rect_around(e.effectiveRect, xform.origin, xform.scale);
                        e.clipRect = elemClipRect;
                    }
                    continue;
                }

                draw_command cmd{};
                cmd.kind = draw_command_kind::rect;
                cmd.fill = fill;
                cmd.rect = {
                    .bounds = e.get_current_rect(),
                    .cornerRadius = e.get_current_corner_radius(),
                    .borderColor = borderColor,
                    .borderWidth = borderWidth,
                };

                pushCmd(cmd);
            }
            else if (e.kind == layout_element_kind::icon)
            {
                const icon_draw_fn* const entry = state.icons.try_find(e.data.icon.icon);
                if (!entry)
                {
                    if (hasTransform)
                    {
                        transform_rect_around(e.effectiveRect, xform.origin, xform.scale);
                        e.clipRect = elemClipRect;
                    }
                    continue;
                }

                const icon_draw_context drawCtx{
                    .bounds = e.get_current_rect(),
                    .color = e.data.icon.color,
                    .halfSize = e.data.icon.halfSize,
                    .thickness = e.data.icon.thickness,
                };

                vp.iconDrawCommands.clear();
                (*entry)(drawCtx, vp.iconDrawCommands);

                for (const draw_command& cmd : vp.iconDrawCommands)
                {
                    pushCmd(cmd);
                }
            }
            else
            {
                const FT_Face face = vp.layout->fonts->find_font(e.data.text.font);

                if (!face)
                {
                    if (hasTransform)
                    {
                        transform_rect_around(e.effectiveRect, xform.origin, xform.scale);
                        e.clipRect = elemClipRect;
                    }
                    continue;
                }

                if (vp.layout->fonts->fonts[e.data.text.font.value - 1].currentPixelSize != e.data.text.fontSize)
                {
                    FT_Set_Pixel_Sizes(face, 0, e.data.text.fontSize);
                    vp.layout->fonts->fonts[e.data.text.font.value - 1].currentPixelSize = e.data.text.fontSize;
                }

                const f32 ascent = f32(face->size->metrics.ascender >> 6);
                const f32 descent = f32(face->size->metrics.descender >> 6);
                f32 capHeight = ascent + descent * 0.5f;

                if (const u32 capGlyph = FT_Get_Char_Index(face, 'H'); capGlyph != 0)
                {
                    if (const expected renderedCap =
                            vp.layout->fonts->get_rendered_glyph({e.data.text.font, e.data.text.fontSize, capGlyph},
                                face);
                        renderedCap && renderedCap->bearingY > 0)
                    {
                        capHeight = f32(renderedCap->bearingY);
                    }
                }

                const rect textRect = e.get_current_rect();
                const f32 baselineOffset = (textRect.height + capHeight) * 0.5f;

                f32 penX = textRect.x;
                const f32 penY = textRect.y;

                for (const shaped_glyph& sg : e.data.text.glyphs)
                {
                    const FT_Face glyphFace = vp.layout->fonts->find_font(sg.font);
                    if (!glyphFace)
                    {
                        continue;
                    }

                    if (vp.layout->fonts->fonts[sg.font.value - 1].currentPixelSize != e.data.text.fontSize)
                    {
                        FT_Set_Pixel_Sizes(glyphFace, 0, e.data.text.fontSize);
                        vp.layout->fonts->fonts[sg.font.value - 1].currentPixelSize = e.data.text.fontSize;
                    }

                    const expected rendered =
                        vp.layout->fonts->get_rendered_glyph({sg.font, e.data.text.fontSize, sg.glyphIndex}, glyphFace);

                    if (!rendered)
                    {
                        continue;
                    }

                    const f32 x = penX + rendered->bearingX;
                    const f32 y = penY + (baselineOffset - rendered->bearingY);

                    const vec2 uvMin{
                        rendered->posX / f32(rendered->atlasWidth),
                        rendered->posY / f32(rendered->atlasHeight),
                    };

                    const vec2 uvSize{
                        rendered->width / f32(rendered->atlasWidth),
                        rendered->height / f32(rendered->atlasHeight),
                    };

                    draw_command cmd{};
                    cmd.kind = draw_command_kind::textured_rect;
                    cmd.fill = sg.color;
                    cmd.texturedRect = {
                        .bounds = rect{x, y, f32(rendered->width), f32(rendered->height)},
                        .uvRect = vec4{uvMin.x, uvMin.y, uvSize.x, uvSize.y},
                        .texture = rendered->atlas,
                    };

                    pushCmd(cmd);

                    penX += rendered->advanceX;
                }
            }

            if (hasTransform)
            {
                transform_rect_around(e.effectiveRect, xform.origin, xform.scale);
                e.clipRect = elemClipRect;
            }
        }

        if (!vp.customDrawCommands.empty())
        {
            for (const auto& cmd : vp.customDrawCommands)
            {
                vp.pendingDrawCommands.push_back(cmd);
            }

            for (u32 i = 0; i < vp.pendingDrawCommands.size32(); ++i)
            {
                vp.pendingDrawCommands[i].order = i;
            }

            std::sort(vp.pendingDrawCommands.begin(),
                vp.pendingDrawCommands.end(),
                [](const layered_draw_command& a, const layered_draw_command& b) noexcept
                { return a.zOrder < b.zOrder || (a.zOrder == b.zOrder && a.order < b.order); });
        }

        bool activeClip = false;
        rect activeClipRect{};

        const auto rectsEqual = [](const rect& a, const rect& b) noexcept
        { return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height; };

        for (const auto& entry : vp.pendingDrawCommands)
        {
            if (entry.hasClipRect != activeClip || (entry.hasClipRect && !rectsEqual(entry.clipRect, activeClipRect)))
            {
                draw_command clipCmd{};
                clipCmd.kind = draw_command_kind::clip;
                clipCmd.clip = {
                    .bounds = entry.hasClipRect ? entry.clipRect : rect{},
                    .enabled = entry.hasClipRect,
                };
                vp.drawCommands.push_back(clipCmd);

                activeClip = entry.hasClipRect;
                activeClipRect = entry.clipRect;
            }

            vp.drawCommands.push_back(entry.cmd);
        }

        if (vp.dpiScale != 1.f)
        {
            for (draw_command& cmd : vp.drawCommands)
            {
                scale_draw_command(cmd, vp.dpiScale);
            }
        }

        if (flushDragDrop)
        {
            bool anyLeftDown = state.mainViewport.mouseDown.contains(mouse_key::left);
            for (const auto& vpPtr : state.viewports.values())
            {
                if (vpPtr && vpPtr->mouseDown.contains(mouse_key::left))
                {
                    anyLeftDown = true;
                    break;
                }
            }

            if (state.dragDrop.delivered || !anyLeftDown)
            {
                state.dragDrop.active = false;
                state.dragDrop.delivered = false;
                state.dragDrop.sourceId = {};
                state.dragDrop.type = {};
                state.dragDrop.data.clear();
            }
        }

        // Batch every glyph written this frame into one upload command per atlas.
        vp.layout->fonts->flush_atlas_uploads();
    }

    void context::begin_frame(span<const input_event> events, time dt, vec2 layoutSize, f32 dpiScale)
    {
        m_impl->vp = &m_impl->mainViewport;
        m_impl->activeViewportId = {};
        m_activeLayout = m_impl->mainViewport.layout;
        m_idSeed = 0u;
        context_access::begin_viewport_frame_impl(*m_impl,
            m_impl->mainViewport,
            m_theme,
            events,
            dt,
            layoutSize,
            dpiScale,
            true);
    }

    void context::begin_viewport_frame(
        viewport_id vp, span<const input_event> events, time dt, vec2 layoutSize, f32 dpiScale)
    {
        viewport_state* const target = m_impl->find_viewport(vp);
        OBLO_ASSERT(target != nullptr);
        if (!target)
        {
            return;
        }
        m_impl->vp = target;
        m_impl->activeViewportId = vp;
        m_activeLayout = target->layout;
        m_idSeed = 0u;
        context_access::begin_viewport_frame_impl(*m_impl, *target, m_theme, events, dt, layoutSize, dpiScale, false);
    }

    void context::end_frame()
    {
        m_impl->vp = &m_impl->mainViewport;
        m_impl->activeViewportId = {};
        m_activeLayout = m_impl->mainViewport.layout;
        m_idSeed = m_impl->mainViewport.idStack.empty() ? 0u : m_impl->mainViewport.idStack.back();
        context_access::end_viewport_frame_impl(*m_impl, m_impl->mainViewport, true);
    }

    void context::end_viewport_frame(viewport_id vp)
    {
        viewport_state* const target = m_impl->find_viewport(vp);
        OBLO_ASSERT(target != nullptr);
        if (!target)
        {
            return;
        }
        context_access::end_viewport_frame_impl(*m_impl, *target, false);
        if (m_impl->vp == target)
        {
            m_impl->vp = &m_impl->mainViewport;
            m_impl->activeViewportId = {};
            m_activeLayout = m_impl->mainViewport.layout;
            m_idSeed = m_impl->mainViewport.idStack.empty() ? 0u : m_impl->mainViewport.idStack.back();
        }
    }

    bool context::is_active(layout_id id) const
    {
        return m_impl->vp->activeId == id;
    }

    bool context::is_hovered(layout_id id) const
    {
        return m_impl->vp->hoveredId == id;
    }

    bool context::was_clicked(layout_id id) const
    {
        return m_impl->vp->itemClickedThisFrame[u32(mouse_key::left)] == id;
    }

    bool context::was_double_clicked(layout_id id) const
    {
        return m_impl->vp->itemDoubleClickedThisFrame == id;
    }

    span<const texture_command> context::get_texture_commands() const
    {
        return m_impl->textureStorage.commands;
    }

    span<const texture> context::get_textures() const
    {
        return m_impl->textureStorage.get_textures();
    }

    h32<texture> context::create_rgba_texture(u32 width, u32 height, span<const byte> rgbaPixels)
    {
        if (width == 0 || height == 0 || rgbaPixels.size() < usize(width) * usize(height) * 4u)
        {
            return {};
        }

        const h32<texture> id = m_impl->textureStorage.create_texture(width, height, texture_format::rgba8_unorm);
        texture* const tex = m_impl->textureStorage.find_texture(id);
        if (!tex)
        {
            return {};
        }

        const u32 srcPitch = width * 4u;
        for (u32 y = 0; y < height; ++y)
        {
            std::memcpy(tex->data.data() + usize(y) * tex->rowPitch, rgbaPixels.data() + usize(y) * srcPitch, srcPitch);
        }

        m_impl->textureStorage.commands.push_back({
            .kind = texture_command_kind::create,
            .create = {.id = id, .width = width, .height = height, .format = texture_format::rgba8_unorm},
        });
        m_impl->textureStorage.commands.push_back({
            .kind = texture_command_kind::update,
            .update = {.id = id, .x = 0, .y = 0, .width = width, .height = height},
        });

        return id;
    }

    span<const draw_command> context::get_draw_commands() const
    {
        return m_impl->vp->drawCommands;
    }

    span<const draw_command> context::get_draw_commands(viewport_id vp) const
    {
        const viewport_state* const target = m_impl->find_viewport(vp);
        return target ? span<const draw_command>{target->drawCommands} : span<const draw_command>{};
    }

    bool context::get_last_frame_rect(layout_id id, rect& out) const
    {
        if (const rect* const r = ui::get_rect(*m_impl->vp->layout, id))
        {
            out = *r;
            return true;
        }

        return false;
    }

    vec2 context::get_scroll_offset(layout_id id) const
    {
        const auto it = m_impl->scrollOffsets.find(id);
        return it != m_impl->scrollOffsets.end() ? it->second : vec2{};
    }

    bool context::is_tree_open(layout_id id) const
    {
        const auto it = m_impl->openTrees.find(id);
        return it != m_impl->openTrees.end() && it->second;
    }

    bool context::is_tree_open_or_init(layout_id id, bool defaultOpen)
    {
        const auto [it, inserted] = m_impl->openTrees.emplace(id, defaultOpen);
        return it->second;
    }

    void context::set_tree_open(layout_id id, bool open)
    {
        m_impl->openTrees[id] = open;
    }

    void context::set_scroll_offset(layout_id id, vec2 offset)
    {
        m_impl->scrollOffsets[id] = offset;
    }

    bool context::begin_drag_drop_source(layout_id sourceId)
    {
        if (m_impl->dragDrop.active && m_impl->dragDrop.sourceId == sourceId)
        {
            return true;
        }

        if (m_impl->vp->activeId == sourceId && m_impl->vp->mouseDown.contains(mouse_key::left))
        {
            const vec2 delta = m_impl->vp->mousePosition - m_impl->vp->mouseClickPosition[u32(mouse_key::left)];
            if (delta.x * delta.x + delta.y * delta.y >= 16.f)
            {
                m_impl->dragDrop.active = true;
                m_impl->dragDrop.delivered = false;
                m_impl->dragDrop.sourceId = sourceId;
                return true;
            }
        }

        return false;
    }

    void context::set_drag_drop_payload(hashed_string_view type, span<const byte> data)
    {
        m_impl->dragDrop.type = type;
        m_impl->dragDrop.data.assign(data.begin(), data.end());
    }

    bool context::begin_drag_drop_target(layout_id targetId)
    {
        if (!m_impl->dragDrop.active)
        {
            return false;
        }

        rect targetRect{};
        if (!get_last_frame_rect(targetId, targetRect) || !targetRect.contains(m_impl->vp->mousePosition))
        {
            return false;
        }

        draw_command highlight{};
        highlight.kind = draw_command_kind::rect;
        highlight.fill = {m_theme.accent.r, m_theme.accent.g, m_theme.accent.b, 0.12f};
        highlight.rect = {
            .bounds = targetRect,
            .cornerRadius = vec4::splat(m_theme.cornerRadius),
            .borderColor = m_theme.accent,
            .borderWidth = 2.f,
        };
        add_layer_draw_command(highlight, draw_layer::overlay);
        return true;
    }

    span<const byte> context::accept_drag_drop_payload(hashed_string_view type)
    {
        if (!m_impl->dragDrop.active || m_impl->dragDrop.type != type ||
            !m_impl->vp->releasedThisFrame.contains(mouse_key::left))
        {
            return {};
        }

        m_impl->dragDrop.delivered = true;
        return m_impl->dragDrop.data;
    }

    void context::add_draw_command(const draw_command& cmd, const rect* clip)
    {
        const z_order baseZ = m_impl->vp->layout ? get_current_z_order(*m_impl->vp->layout) : z_order{};
        add_layer_draw_command(cmd, baseZ, clip);
    }

    void context::add_layer_draw_command(const draw_command& cmd, draw_layer layer, const rect* clip)
    {
        add_layer_draw_command(cmd, z_order{layer}, clip);
    }

    void context::add_layer_draw_command(const draw_command& cmd, z_order order, const rect* clip)
    {
        rect effectiveClip{};
        const bool inheritClip = m_impl->vp->layout && order.layer <= get_current_z_order(*m_impl->vp->layout).layer;
        bool hasClip = inheritClip && get_current_clip_rect(*m_impl->vp->layout, effectiveClip);

        if (clip)
        {
            if (hasClip)
            {
                const f32 x0 = max(effectiveClip.x, clip->x);
                const f32 y0 = max(effectiveClip.y, clip->y);
                const f32 x1 = min(effectiveClip.x + effectiveClip.width, clip->x + clip->width);
                const f32 y1 = min(effectiveClip.y + effectiveClip.height, clip->y + clip->height);
                effectiveClip = {x0, y0, max(0.f, x1 - x0), max(0.f, y1 - y0)};
            }
            else
            {
                effectiveClip = *clip;
                hasClip = true;
            }
        }

        draw_command outCmd = cmd;
        if (m_impl->vp->layout && m_impl->vp->layout->transformStack.size() > 1)
        {
            const u32 tIdx = m_impl->vp->layout->transformStack.back();
            if (tIdx != 0 && tIdx < m_impl->vp->layout->transforms.size())
            {
                const transform_2d xform = m_impl->vp->layout->transforms[tIdx];
                transform_draw_command_around(outCmd, xform.origin, xform.scale);
            }
        }

        m_impl->vp->customDrawCommands.push_back({
            .cmd = outCmd,
            .clipRect = effectiveClip,
            .zOrder = order,
            .hasClipRect = hasClip,
        });
    }

    void context::draw_line(vec2 p0, vec2 p1, color c, f32 thickness, const rect* clip)
    {
        OBLO_ASSERT(std::isfinite(p0.x) && std::isfinite(p0.y) && std::isfinite(p1.x) && std::isfinite(p1.y));

        draw_command cmd{};
        cmd.kind = draw_command_kind::line;
        cmd.fill = c;
        cmd.line = {
            .p0 = p0,
            .p1 = p1,
            .thickness = thickness,
        };

        add_draw_command(cmd, clip);
    }

    void context::draw_cubic_bezier(vec2 p0, vec2 p1, vec2 p2, vec2 p3, color c, f32 thickness, const rect* clip)
    {
        OBLO_ASSERT(std::isfinite(p0.x) && std::isfinite(p0.y) && std::isfinite(p1.x) && std::isfinite(p1.y) &&
            std::isfinite(p2.x) && std::isfinite(p2.y) && std::isfinite(p3.x) && std::isfinite(p3.y));

        draw_command cmd{};
        cmd.kind = draw_command_kind::cubic_bezier;
        cmd.fill = c;
        cmd.cubicBezier = {
            .p0 = p0,
            .p1 = p1,
            .p2 = p2,
            .p3 = p3,
            .thickness = thickness,
        };

        add_draw_command(cmd, clip);
    }

    void context::draw_triangle(vec2 p0, vec2 p1, vec2 p2, color c, const rect* clip)
    {
        draw_command cmd{};
        cmd.kind = draw_command_kind::triangle;
        cmd.fill = c;
        cmd.triangle = {
            .p0 = p0,
            .p1 = p1,
            .p2 = p2,
        };

        add_draw_command(cmd, clip);
    }

    void context::draw_text(vec2 pos, string_view text, color c, font_id font, u16 fontSize, const rect* clip)
    {
        const font_state current = get_current_font();
        const font_id resolvedFont = font ? font : current.font;
        const u16 resolvedSize = fontSize ? fontSize : current.fontSize;
        if (!resolvedFont || resolvedSize == 0 || text.empty())
        {
            return;
        }

        const FT_Face primaryFace = m_impl->vp->layout->fonts->find_font(resolvedFont);
        if (!primaryFace)
        {
            return;
        }

        if (m_impl->vp->layout->fonts->fonts[resolvedFont.value - 1].currentPixelSize != resolvedSize)
        {
            FT_Set_Pixel_Sizes(primaryFace, 0, resolvedSize);
            m_impl->vp->layout->fonts->fonts[resolvedFont.value - 1].currentPixelSize = resolvedSize;
        }

        const f32 ascent = f32(primaryFace->size->metrics.ascender >> 6);
        f32 penX = pos.x;
        const f32 penY = pos.y;

        for (const char *it = text.data(), *end = text.data() + text.size(); it != end;)
        {
            // Minimal UTF-8 decode for draw_text
            u32 cp = u8(*it++);
            if ((cp & 0xE0u) == 0xC0u && it < end)
            {
                cp = ((cp & 0x1Fu) << 6) | (u8(*it++) & 0x3Fu);
            }
            else if ((cp & 0xF0u) == 0xE0u && it + 1 < end)
            {
                cp = ((cp & 0x0Fu) << 12) | ((u8(it[0]) & 0x3Fu) << 6) | (u8(it[1]) & 0x3Fu);
                it += 2;
            }
            else if ((cp & 0xF8u) == 0xF0u && it + 2 < end)
            {
                cp = ((cp & 0x07u) << 18) | ((u8(it[0]) & 0x3Fu) << 12) | ((u8(it[1]) & 0x3Fu) << 6) |
                    (u8(it[2]) & 0x3Fu);
                it += 3;
            }

            const resolved_codepoint resolved = m_impl->vp->layout->fonts->resolve_codepoint(resolvedFont, cp);
            if (resolved.glyphIndex == 0 || !resolved.face)
            {
                continue;
            }

            const expected rendered =
                m_impl->vp->layout->fonts->get_rendered_glyph({resolved.font, resolvedSize, resolved.glyphIndex},
                    resolved.face);
            if (!rendered)
            {
                continue;
            }

            const f32 x = penX + rendered->bearingX;
            const f32 y = penY + (ascent - rendered->bearingY);

            draw_command cmd{};
            cmd.kind = draw_command_kind::textured_rect;
            cmd.fill = c;
            cmd.texturedRect = {
                .bounds = {x, y, f32(rendered->width), f32(rendered->height)},
                .uvRect =
                    {
                        rendered->posX / f32(rendered->atlasWidth),
                        rendered->posY / f32(rendered->atlasHeight),
                        rendered->width / f32(rendered->atlasWidth),
                        rendered->height / f32(rendered->atlasHeight),
                    },
                .texture = rendered->atlas,
            };
            add_draw_command(cmd, clip);
            penX += rendered->advanceX;
        }
    }

    panel_scope::~panel_scope()
    {
        if (m_ctx)
        {
            end_container(m_ctx->get_layout());
        }
    }

    panel_scope panel(context& ctx, layout_id id, const panel_style& style)
    {
        const container_descriptor desc{
            .elementId = id,
            .direction = style.direction,
            .width = style.width,
            .height = style.height,
            .backgroundColor = style.backgroundColor,
            .cornerRadius = vec4::splat(style.cornerRadius),
            .childGap = style.gap,
            .padding = style.padding,
            .alignment = style.alignment,
            .animation = style.animation,
        };

        ui::begin_container(ctx.get_layout(), desc);

        return panel_scope{ctx};
    }

    panel_scope scroll_area(context& ctx, layout_id id, const scroll_area_style& style)
    {
        vec2 offset = ctx.get_scroll_offset(id);
        rect bounds{};
        vec2 contentSize{};
        const bool hasBounds = ctx.get_last_frame_rect(id, bounds);
        const bool hasContent = ui::get_content_size(ctx.get_layout(), id, contentSize);

        const f32 innerH = max(bounds.height - style.padding.top - style.padding.bottom, 0.f);
        const f32 maxScrollY = (hasBounds && hasContent) ? max(contentSize.y - innerH, 0.f) : 0.f;

        const theme& t = ctx.get_theme();
        const f32 sbW = t.scrollbarWidth;

        const f32 trackY = bounds.y + 2.f;
        const f32 trackH = max(bounds.height - 4.f, 0.f);

        ctx.push_id(id.value);
        const layout_id trackId = ctx.make_id("scrollbar_track");
        ctx.pop_id();

        const bool hasBar = hasBounds && maxScrollY > 0.f;

        if (hasBounds && ctx.mouse_wheel().y != 0.f && ctx.is_hovered_or_descendant(id))
        {
            offset.y -= ctx.mouse_wheel().y * style.scrollSpeed;
            ctx.consume_mouse_wheel();
        }

        if (hasBar && ctx.is_active(trackId))
        {
            const f32 visibleRatio = min(max(innerH / max(contentSize.y, 1.f), 0.1f), 1.f);
            const f32 thumbH = max(trackH * visibleRatio, 16.f);

            offset.y = (ctx.mouse_position().y - thumbH * 0.5f - trackY) / max(trackH - thumbH, 1.f) * maxScrollY;
        }

        offset.y = min(max(offset.y, 0.f), maxScrollY);
        ctx.set_scroll_offset(id, offset);

        const container_descriptor desc{
            .elementId = id,
            .direction = style.direction,
            .width = style.width,
            .height = style.height,
            .backgroundColor = style.backgroundColor,
            .cornerRadius = vec4::splat(style.cornerRadius),
            .borderColor = style.borderColor,
            .borderWidth = style.borderWidth,
            .childGap = style.gap,
            .padding = style.padding,
            .scrollOffset = offset,
            .clipChildren = true,
        };

        ui::begin_container(ctx.get_layout(), desc);

        if (hasBar)
        {
            const f32 visibleRatio = min(max(innerH / max(contentSize.y, 1.f), 0.1f), 1.f);
            const f32 thumbH = max(trackH * visibleRatio, 16.f);
            const f32 scrollRatio = offset.y / maxScrollY;
            const f32 thumbY = trackY + scrollRatio * max(trackH - thumbH, 0.f);

            const bool trackActive = ctx.is_active(trackId);
            const bool trackHovered = ctx.is_hovered(trackId);

            {
                auto track = container_builder{}
                                 .id(trackId)
                                 .width(fixed_size(sbW))
                                 .height(fixed_size(trackH))
                                 .background_color(t.scrollbarTrack)
                                 .corner_radius(sbW * 0.5f)
                                 .floating(floating_config{
                                     .anchorId = id,
                                     .anchorPoint = alignment::top_right(),
                                     .selfPoint = alignment::top_right(),
                                     .offset = {-2.f, 2.f},
                                 })
                                 .build(ctx.get_layout());

                auto thumb =
                    container_builder{}
                        .width(fixed_size(sbW))
                        .height(fixed_size(thumbH))
                        .background_color(trackActive || trackHovered ? t.scrollbarThumbHovered : t.scrollbarThumb)
                        .corner_radius(sbW * 0.5f)
                        .floating(floating_config{
                            .anchorId = trackId,
                            .anchorPoint = alignment::top_left(),
                            .selfPoint = alignment::top_left(),
                            .offset = {0.f, thumbY - trackY},
                        })
                        .build(ctx.get_layout());
            }
        }

        return panel_scope{ctx};
    }

    void open_popup(context& ctx, layout_id id)
    {
        ctx.set_popup_open(id, true);
        context_access::get(ctx).mark_popup_opened(id);
    }

    void close_popup(context& ctx, layout_id id)
    {
        ctx.set_popup_open(id, false);
    }

    void toggle_popup(context& ctx, layout_id id)
    {
        if (ctx.is_popup_open(id))
        {
            close_popup(ctx, id);
        }
        else
        {
            open_popup(ctx, id);
        }
    }

    bool begin_popup(context& ctx, layout_id id, vec2 position, bool modal)
    {
        if (!ctx.is_popup_open(id))
        {
            return false;
        }

        rect popupRect{};
        const bool hasRect = ctx.get_last_frame_rect(id, popupRect);

        if (ctx.key_pressed_this_frame(keyboard_key::escape))
        {
            ctx.set_popup_open(id, false);
            return false;
        }

        if (!modal && hasRect && ctx.mouse_clicked_this_frame(mouse_key::left))
        {
            const vec2 clickPos = ctx.mouse_click_position(mouse_key::left);
            if (!popupRect.contains(clickPos) && !context_access::get(ctx).is_inside_submenu(id, clickPos))
            {
                ctx.set_popup_open(id, false);
                return false;
            }
        }

        if (!modal && hasRect && !context_access::get(ctx).popup_opened_this_frame(id) &&
            ctx.mouse_clicked_this_frame(mouse_key::right) &&
            !popupRect.contains(ctx.mouse_click_position(mouse_key::right)) &&
            !context_access::get(ctx).is_inside_submenu(id, ctx.mouse_click_position(mouse_key::right)))
        {
            ctx.set_popup_open(id, false);
            return false;
        }

        const theme& t = ctx.get_theme();
        const draw_layer layer = modal ? draw_layer::modal : draw_layer::popup;

        if (modal)
        {
            draw_command dimCmd{};
            dimCmd.kind = draw_command_kind::rect;
            dimCmd.fill = {0.f, 0.f, 0.f, 0.5f};
            dimCmd.rect = {.bounds = {0.f, 0.f, 10000.f, 10000.f}};
            ctx.add_layer_draw_command(dimCmd, z_order{layer, 0, 0});
        }

        const container_descriptor desc{
            .elementId = id,
            .direction = layout_direction::top_to_bottom,
            .width = fit_size(140.f, 0.f),
            .height = fit_size(),
            .backgroundColor = t.popupBg,
            .cornerRadius = vec4::splat(t.cornerRadius),
            .borderColor = t.border,
            .borderWidth = t.borderWidth,
            .childGap = 2.f,
            .padding = {6.f, 6.f, 6.f, 6.f},
            .floating =
                {
                    .anchorId = {},
                    .anchorPoint = modal ? alignment::center() : alignment::top_left(),
                    .selfPoint = modal ? alignment::center() : alignment::top_left(),
                    .offset = position,
                    .layer = layer,
                    .localOffset = modal ? u16{1} : u16{0},
                    .ignoreParentClip = true,
                    .anchorToViewport = true,
                },
            .isFloating = true,
        };

        context_access::get(ctx).push_popup(id);

        ui::begin_container(ctx.get_layout(), desc);
        return true;
    }

    bool begin_popup_anchored(
        context& ctx, layout_id id, layout_id anchorId, alignment anchorPoint, alignment selfPoint, vec2 offset)
    {
        if (!ctx.is_popup_open(id))
        {
            return false;
        }

        rect popupRect{};
        const bool hasRect = ctx.get_last_frame_rect(id, popupRect);

        if (ctx.key_pressed_this_frame(keyboard_key::escape))
        {
            ctx.set_popup_open(id, false);
            return false;
        }

        if (hasRect && ctx.mouse_clicked_this_frame(mouse_key::left))
        {
            const vec2 clickPos = ctx.mouse_click_position(mouse_key::left);
            if (!popupRect.contains(clickPos))
            {
                ctx.set_popup_open(id, false);
                return false;
            }
        }

        const theme& t = ctx.get_theme();

        const container_descriptor desc{
            .elementId = id,
            .direction = layout_direction::top_to_bottom,
            .width = fit_size(180.f, 0.f),
            .height = fit_size(),
            .backgroundColor = t.popupBg,
            .cornerRadius = vec4::splat(t.cornerRadius),
            .borderColor = t.border,
            .borderWidth = t.borderWidth,
            .childGap = 2.f,
            .padding = {6.f, 6.f, 6.f, 6.f},
            .floating =
                {
                    .anchorId = anchorId,
                    .anchorPoint = anchorPoint,
                    .selfPoint = selfPoint,
                    .offset = offset,
                    .layer = draw_layer::popup,
                    .ignoreParentClip = true,
                },
            .isFloating = true,
            .clipChildren = true,
        };

        context_access::get(ctx).push_popup(id);

        ui::begin_container(ctx.get_layout(), desc);
        return true;
    }

    void end_popup(context& ctx)
    {
        context_access::get(ctx).pop_popup();
        ui::end_container(ctx.get_layout());
    }

    bool begin_menu_bar(context& ctx, layout_id id)
    {
        const theme& t = ctx.get_theme();
        const container_descriptor desc{
            .elementId = id,
            .direction = layout_direction::left_to_right,
            .width = percent_size(1.f),
            .height = fit_size(26.f, 0.f),
            .backgroundColor = t.panelBg,
            .borderColor = t.border,
            .borderWidth = 0.f,
            .childGap = 4.f,
            .padding = {8.f, 8.f, 3.f, 3.f},
            .alignment = alignment::center_left(),
        };

        ui::begin_container(ctx.get_layout(), desc);
        return true;
    }

    void end_menu_bar(context& ctx)
    {
        ui::end_container(ctx.get_layout());
    }

    bool begin_menu(context& ctx, layout_id id, hashed_string_view labelText, menu_placement placement)
    {
        const theme& t = ctx.get_theme();

        const layout_id popupId = [&]
        {
            ctx.push_id(id.value);
            const layout_id popup = ctx.make_id("popup");
            ctx.pop_id();
            return popup;
        }();

        if (placement == menu_placement::right)
        {
            const bool hovered = ctx.is_hovered(id);

            rect popupRect{};
            const bool hasPopupRect = ctx.get_last_frame_rect(popupId, popupRect);
            const bool popupHovered = hasPopupRect && popupRect.contains(ctx.mouse_position());
            const bool open = hovered || popupHovered;

            const container_descriptor desc{
                .elementId = id,
                .direction = layout_direction::left_to_right,
                .width = fill_size(),
                .height = fit_size(),
                .backgroundColor = hovered || open ? t.frameBgHovered : color{0.f, 0.f, 0.f, 0.f},
                .cornerRadius = vec4::splat(3.f),
                .childGap = 8.f,
                .padding = {8.f, 8.f, 4.f, 4.f},
                .alignment = alignment::center_left(),
            };

            ui::begin_container(ctx.get_layout(), desc);

            const font_state currentFont = resolve_font(ctx, {}, 0);

            const f32 checkSlot = f32(currentFont.fontSize);

            {
                auto slot = container_builder{}
                                .width(fixed_size(checkSlot))
                                .height(fixed_size(checkSlot))
                                .build(ctx.get_layout());
            }

            add_text(ctx.get_layout(),
                {
                    .text = labelText,
                    .color = t.text,
                    .font = currentFont.font,
                    .fontSize = currentFont.fontSize,
                });

            {
                auto iconBox = container_builder{}
                                   .width(fixed_size(checkSlot * 0.6f))
                                   .height(fixed_size(checkSlot * 0.6f))
                                   .align(alignment::center())
                                   .floating({
                                       .anchorPoint = alignment::center_right(),
                                       .selfPoint = alignment::center_right(),
                                       .offset = {-8.f, 0.f},
                                   })
                                   .build(ctx.get_layout());

                add_icon(ctx.get_layout(),
                    {
                        .icon = ctx.get_builtin_icons().chevronRight,
                        .color = t.text,
                        .size = checkSlot * 0.6f,
                        .halfSize = checkSlot * 0.25f,
                        .thickness = max(1.5f, checkSlot * 0.1f),
                    });
            }

            ui::end_container(ctx.get_layout());

            if (!open)
            {
                return false;
            }

            const container_descriptor popupDesc{
                .elementId = popupId,
                .direction = layout_direction::top_to_bottom,
                .width = fit_size(140.f, 0.f),
                .height = fit_size(),
                .backgroundColor = t.popupBg,
                .cornerRadius = vec4::splat(t.cornerRadius),
                .borderColor = t.border,
                .borderWidth = t.borderWidth,
                .childGap = 2.f,
                .padding = {6.f, 6.f, 6.f, 6.f},
                .floating =
                    {
                        .anchorId = id,
                        .anchorPoint = {alignment_x::right, alignment_y::top},
                        .selfPoint = alignment::top_left(),
                        .offset = {2.f, -2.f},
                        .ignoreParentClip = true,
                    },
                .isFloating = true,
            };

            const layout_id ownerId = context_access::get(ctx).current_popup();

            if (ownerId != layout_id{})
            {
                context_access::get(ctx).set_submenu_owner(popupId, ownerId);
            }

            context_access::get(ctx).push_popup(popupId);

            ui::begin_container(ctx.get_layout(), popupDesc);
            return true;
        }

        const bool open = ctx.is_popup_open(id);
        const button_style btnStyle{
            .idleColor = open ? t.frameBgHovered : color{0.f, 0.f, 0.f, 0.f},
            .hoverColor = t.frameBgHovered,
            .activeColor = t.frameBgActive,
            .textColor = t.text,
            .cornerRadius = 3.f,
            .padding = {8.f, 8.f, 3.f, 3.f},
        };

        if (button(ctx, id, labelText, btnStyle))
        {
            ctx.set_popup_open(id, !open);
        }

        if (!ctx.is_popup_open(id))
        {
            return false;
        }

        rect btnRect{};
        vec2 popupPos{};
        if (ctx.get_last_frame_rect(id, btnRect))
        {
            popupPos = {btnRect.x, btnRect.y + btnRect.height + 2.f};
        }

        if (ctx.key_pressed_this_frame(keyboard_key::escape))
        {
            ctx.set_popup_open(id, false);
            return false;
        }

        rect popupRect{};
        if (ctx.get_last_frame_rect(popupId, popupRect) && ctx.mouse_clicked_this_frame(mouse_key::left))
        {
            const vec2 clickPos = ctx.mouse_click_position(mouse_key::left);
            if (!popupRect.contains(clickPos) && !btnRect.contains(clickPos) &&
                !context_access::get(ctx).is_inside_submenu(popupId, clickPos))
            {
                ctx.set_popup_open(id, false);
                return false;
            }
        }

        const container_descriptor desc{
            .elementId = popupId,
            .direction = layout_direction::top_to_bottom,
            .width = fit_size(160.f, 0.f),
            .height = fit_size(),
            .backgroundColor = t.popupBg,
            .cornerRadius = vec4::splat(t.cornerRadius),
            .borderColor = t.border,
            .borderWidth = t.borderWidth,
            .childGap = 2.f,
            .padding = {4.f, 4.f, 4.f, 4.f},
            .floating =
                {
                    .anchorId = id,
                    .anchorPoint = alignment::bottom_left(),
                    .selfPoint = alignment::top_left(),
                    .offset = {0.f, 2.f},
                    .layer = draw_layer::popup,
                    .ignoreParentClip = true,
                },
            .isFloating = true,
        };

        context_access::get(ctx).push_popup(popupId);

        ui::begin_container(ctx.get_layout(), desc);
        return true;
    }

    void end_menu(context& ctx)
    {
        context_access::get(ctx).pop_popup();
        ui::end_container(ctx.get_layout());
    }

    bool menu_item(context& ctx, layout_id id, hashed_string_view labelText, hashed_string_view shortcut, bool checked)
    {
        const theme& t = ctx.get_theme();
        const bool hovered = ctx.is_hovered(id);

        const container_descriptor desc{
            .elementId = id,
            .direction = layout_direction::left_to_right,
            .width = fill_size(),
            .height = fit_size(),
            .backgroundColor = hovered ? t.frameBgHovered : color{0.f, 0.f, 0.f, 0.f},
            .cornerRadius = vec4::splat(3.f),
            .childGap = 8.f,
            .padding = {8.f, 8.f, 4.f, 4.f},
            .alignment = alignment::center_left(),
        };

        ui::begin_container(ctx.get_layout(), desc);

        const font_state currentFont = resolve_font(ctx, {}, 0);

        const f32 checkSlot = f32(currentFont.fontSize);

        if (checked)
        {
            add_icon(ctx.get_layout(),
                {
                    .icon = ctx.get_builtin_icons().checkmark,
                    .color = t.accent,
                    .size = checkSlot,
                    .thickness = max(1.5f, checkSlot * 0.11f),
                });
        }
        else
        {
            auto slot =
                container_builder{}.width(fixed_size(checkSlot)).height(fixed_size(checkSlot)).build(ctx.get_layout());
        }

        add_text(ctx.get_layout(),
            {
                .text = labelText,
                .color = t.text,
                .font = currentFont.font,
                .fontSize = currentFont.fontSize,
            });

        if (!shortcut.empty())
        {
            add_text(ctx.get_layout(),
                {
                    .text = shortcut,
                    .color = t.textDisabled,
                    .font = currentFont.font,
                    .fontSize = currentFont.fontSize,
                });
        }

        ui::end_container(ctx.get_layout());
        return ctx.was_clicked(id);
    }

    bool tree_node(context& ctx, layout_id id, hashed_string_view labelText, const tree_node_flags& flags)
    {
        const bool open = !flags.leaf && ctx.is_tree_open_or_init(id, flags.defaultOpen);
        const theme& t = ctx.get_theme();
        const bool hovered = ctx.is_hovered(id);

        color bg{};

        if (flags.selected)
        {
            bg = {t.accent.r, t.accent.g, t.accent.b, t.selectionAlpha};
        }
        else if (hovered)
        {
            bg = t.hoverOverlay;
        }

        const f32 indent = f32(flags.indentDepth) * 16.f;

        const container_descriptor rowDesc{
            .elementId = id,
            .direction = layout_direction::left_to_right,
            .width = percent_size(1.f),
            .height = flags.fixedHeight > 0.f ? fixed_size(flags.fixedHeight) : fit_size(),
            .backgroundColor = bg,
            .cornerRadius = vec4::splat(5.f),
            .childGap = 6.f,
            .padding = {6.f + indent, 6.f, 3.f, 3.f},
            .alignment = alignment::center_left(),
        };

        ui::begin_container(ctx.get_layout(), rowDesc);

        const font_state currentFont = resolve_font(ctx, {}, 0);

        hashed_string_view shown = labelText;
        string_builder truncated;

        rect rowRect{};
        const bool hasRowRect = id != layout_id{} && ctx.get_last_frame_rect(id, rowRect);

        const f32 availableTextWidth = rowRect.width - 30.f - indent;
        if (hasRowRect && availableTextWidth > 2.f)
        {
            shown = truncate_to_width(ctx, truncated, labelText, currentFont, availableTextWidth);
        }

        if (!flags.leaf)
        {
            add_icon(ctx.get_layout(),
                {
                    .icon = open ? ctx.get_builtin_icons().chevronDown : ctx.get_builtin_icons().chevronRight,
                    .color = t.textDisabled,
                    .size = 12.f,
                    .halfSize = 3.5f,
                    .thickness = 1.5f,
                });
        }
        else
        {
            auto iconSpacer =
                container_builder{}.width(fixed_size(12.f)).height(fixed_size(12.f)).build(ctx.get_layout());
        }

        add_text(ctx.get_layout(),
            {
                .text = shown,
                .color = ctx.is_disabled() ? t.textDisabled : t.text,
                .font = currentFont.font,
                .fontSize = currentFont.fontSize,
            });

        ui::end_container(ctx.get_layout());

        bool nowOpen = open;
        if (!flags.leaf && !ctx.is_disabled() && ctx.was_clicked(id))
        {
            nowOpen = !open;
            ctx.set_tree_open(id, nowOpen);
        }

        if (nowOpen && !flags.noTreePush)
        {
            const container_descriptor childIndent{
                .direction = layout_direction::top_to_bottom,
                .width = percent_size(1.f),
                .height = fit_size(),
                .childGap = 2.f,
                .padding = {16.f, 0.f, 2.f, 2.f},
            };
            ui::begin_container(ctx.get_layout(), childIndent);
        }

        return nowOpen;
    }

    void tree_pop(context& ctx)
    {
        ui::end_container(ctx.get_layout());
    }

    bool collapsing_header(context& ctx, layout_id id, hashed_string_view labelText, bool defaultOpen)
    {
        const bool open = ctx.is_tree_open_or_init(id, defaultOpen);
        const theme& t = ctx.get_theme();
        const bool hovered = ctx.is_hovered(id);

        const container_descriptor desc{
            .elementId = id,
            .direction = layout_direction::top_to_bottom,
            .width = percent_size(1.f),
            .height = fit_size(),
            .backgroundColor = hovered ? t.hoverOverlay : t.subtleOverlay,
            .cornerRadius = vec4::splat(5.f),
        };

        ui::begin_container(ctx.get_layout(), desc);
        {
            const container_descriptor rowDesc{
                .direction = layout_direction::left_to_right,
                .width = percent_size(1.f),
                .height = fit_size(),
                .childGap = 8.f,
                .padding = {8.f, 8.f, 6.f, 6.f},
                .alignment = alignment::center_left(),
            };

            ui::begin_container(ctx.get_layout(), rowDesc);
            const font_state currentFont = resolve_font(ctx, {}, 0);
            add_icon(ctx.get_layout(),
                {
                    .icon = open ? ctx.get_builtin_icons().chevronDown : ctx.get_builtin_icons().chevronRight,
                    .color = t.textDisabled,
                    .size = 12.f,
                    .halfSize = 3.5f,
                    .thickness = 1.5f,
                });
            add_text(ctx.get_layout(),
                {
                    .text = labelText,
                    .color = t.text,
                    .font = currentFont.font,
                    .fontSize = currentFont.fontSize,
                });
            ui::end_container(ctx.get_layout());

            auto hairline = container_builder{}
                                .width(percent_size(1.f))
                                .height(fixed_size(1.f))
                                .background_color(t.border)
                                .build(ctx.get_layout());
        }
        ui::end_container(ctx.get_layout());

        bool nowOpen = open;
        if (!ctx.is_disabled() && ctx.was_clicked(id))
        {
            nowOpen = !open;
            ctx.set_tree_open(id, nowOpen);
        }

        return nowOpen;
    }

    bool selectable(context& ctx, layout_id id, hashed_string_view labelText, bool selected)
    {
        const theme& t = ctx.get_theme();
        const bool hovered = ctx.is_hovered(id);

        color bg{0.f, 0.f, 0.f, 0.f};
        if (selected)
        {
            bg = {t.accent.r, t.accent.g, t.accent.b, 0.30f};
        }
        else if (hovered)
        {
            bg = t.frameBgHovered;
        }

        const container_descriptor desc{
            .elementId = id,
            .direction = layout_direction::left_to_right,
            .width = percent_size(1.f),
            .height = fit_size(),
            .backgroundColor = bg,
            .cornerRadius = vec4::splat(3.f),
            .padding = {6.f, 6.f, 4.f, 4.f},
            .alignment = alignment::center_left(),
        };

        ui::begin_container(ctx.get_layout(), desc);
        const font_state currentFont = resolve_font(ctx, {}, 0);
        add_text(ctx.get_layout(),
            {
                .text = labelText,
                .color = ctx.is_disabled() ? t.textDisabled : t.text,
                .font = currentFont.font,
                .fontSize = currentFont.fontSize,
            });
        ui::end_container(ctx.get_layout());

        return !ctx.is_disabled() && ctx.was_clicked(id);
    }

    void separator(context& ctx, f32 thickness)
    {
        const theme& t = ctx.get_theme();
        const container_descriptor desc{
            .width = percent_size(1.f),
            .height = fixed_size(thickness),
            .backgroundColor = t.border,
        };
        ui::begin_container(ctx.get_layout(), desc);
        ui::end_container(ctx.get_layout());
    }

    void tooltip(context& ctx, layout_id targetId, hashed_string_view text)
    {
        if (!ctx.is_hovered(targetId) || text.empty())
        {
            return;
        }

        // Require the pointer to rest on the element for a short while before showing the tooltip.
        if (!context_access::get(ctx).tooltip_ready(targetId))
        {
            return;
        }

        const theme& t = ctx.get_theme();
        rect targetRect{};
        const vec2 offset = ctx.get_last_frame_rect(targetId, targetRect)
            ? (ctx.mouse_position() - targetRect.position() + vec2{14.f, 18.f})
            : vec2{0.f, 4.f};

        const container_descriptor desc{
            .direction = layout_direction::left_to_right,
            .width = fit_size(),
            .height = fit_size(),
            .backgroundColor = t.popupBg,
            .cornerRadius = vec4::splat(4.f),
            .borderColor = t.border,
            .borderWidth = 1.f,
            .padding = {8.f, 8.f, 4.f, 4.f},
            .floating =
                {
                    .anchorId = targetId,
                    .anchorPoint = alignment::top_left(),
                    .selfPoint = alignment::top_left(),
                    .offset = offset,
                    .layer = draw_layer::tooltip,
                    .ignoreParentClip = true,
                },
            .isFloating = true,
        };

        ui::begin_container(ctx.get_layout(), desc);
        const font_state currentFont = resolve_font(ctx, {}, 0);
        add_text(ctx.get_layout(),
            {
                .text = text,
                .color = t.text,
                .font = currentFont.font,
                .fontSize = currentFont.fontSize,
            });
        ui::end_container(ctx.get_layout());
    }

    namespace
    {
        template <typename T,
            typename FormatEditFn,
            typename ParseEditFn,
            typename FormatDisplayFn,
            typename ApplyDragFn>
        bool drag_value(context& ctx,
            layout_id id,
            T& value,
            f32 speed,
            T minVal,
            T maxVal,
            sizing width,
            color accent,
            FormatEditFn&& formatEdit,
            ParseEditFn&& parseEdit,
            FormatDisplayFn&& formatDisplay,
            ApplyDragFn&& applyDrag)
        {
            const theme& t = ctx.get_theme();
            auto& edit = context_access::get(ctx).dragEdit;

            if (!ctx.is_disabled() && edit.id != id && ctx.was_double_clicked(id))
            {
                edit.length = formatEdit(value, edit.buffer, u32(sizeof(edit.buffer) - 1));
                edit.buffer[edit.length] = '\0';
                edit.id = id;
                ctx.focus_text_input(id, true);
            }

            if (edit.id == id)
            {
                const bool escaped = ctx.key_pressed_this_frame(keyboard_key::escape);
                const bool entered = ctx.key_pressed_this_frame(keyboard_key::enter);

                text_input(ctx,
                    id,
                    edit.buffer,
                    edit.length,
                    u32(sizeof(edit.buffer) - 1),
                    {},
                    {
                        .backgroundColor = t.frameBgActive,
                        .focusedBackgroundColor = t.frameBgActive,
                        .textColor = t.text,
                        .cornerRadius = t.cornerRadius,
                        .padding = {6.f, 6.f, 4.f, 4.f},
                        .width = width,
                        .centerText = true,
                    });

                if (escaped)
                {
                    edit.id = {};
                    return false;
                }

                if (entered || !ctx.is_text_input_focused(id))
                {
                    edit.buffer[edit.length] = '\0';
                    T newVal{};
                    edit.id = {};
                    if (parseEdit(edit.buffer, edit.length, newVal))
                    {
                        if (minVal < maxVal)
                        {
                            newVal = min(max(newVal, minVal), maxVal);
                        }
                        if (newVal != value)
                        {
                            value = newVal;
                            return true;
                        }
                    }
                }

                return false;
            }

            const bool hovered = ctx.is_hovered(id);
            const bool active = ctx.is_active(id);

            if (hovered || active)
            {
                ctx.set_cursor(cursor_shape::resize_ew);
            }

            bool changed = false;
            if (!ctx.is_disabled() && active && ctx.mouse_down_this_frame(mouse_key::left))
            {
                const f32 dx = ctx.mouse_delta().x;
                if (dx != 0.f)
                {
                    T newVal = applyDrag(value, dx, speed);
                    if (minVal < maxVal)
                    {
                        newVal = min(max(newVal, minVal), maxVal);
                    }
                    if (newVal != value)
                    {
                        value = newVal;
                        changed = true;
                    }
                }
            }

            char buf[32];
            const u32 len = formatDisplay(value, buf, u32(sizeof(buf) - 1));
            buf[len] = '\0';

            const container_descriptor desc{
                .elementId = id,
                .direction = layout_direction::left_to_right,
                .width = width,
                .height = fit_size(),
                .backgroundColor = active ? t.frameBgActive : (hovered ? t.frameBgHovered : t.frameBg),
                .cornerRadius = vec4::splat(t.cornerRadius),
                .borderColor = active ? t.accent : t.border,
                .borderWidth = 1.f,
                .padding = {8.f, 8.f, 4.f, 4.f},
                .alignment = alignment::center(),
            };

            ui::begin_container(ctx.get_layout(), desc);
            if (accent.a > 0.f)
            {
                const container_descriptor accentDesc{
                    .width = fixed_size(3.f),
                    .height = percent_size(1.f),
                    .backgroundColor = accent,
                    .cornerRadius = vec4::splat(1.5f),
                    .floating =
                        {
                            .anchorPoint = alignment::center_left(),
                            .selfPoint = alignment::center_left(),
                            .offset = {4.f, 0.f},
                        },
                    .isFloating = true,
                };
                ui::begin_container(ctx.get_layout(), accentDesc);
                ui::end_container(ctx.get_layout());
            }
            const font_state currentFont = resolve_font(ctx, {}, 0);
            add_text(ctx.get_layout(),
                {
                    .text = hashed_string_view{buf},
                    .color = ctx.is_disabled() ? t.textDisabled : t.text,
                    .font = currentFont.font,
                    .fontSize = currentFont.fontSize,
                });
            ui::end_container(ctx.get_layout());

            return changed;
        }
    }

    bool drag_float(
        context& ctx, layout_id id, f32& value, f32 speed, f32 minVal, f32 maxVal, sizing width, color accent)
    {
        return drag_value(
            ctx,
            id,
            value,
            speed,
            minVal,
            maxVal,
            width,
            accent,
            [](f32 v, char* buf, u32 cap) -> u32
            {
                auto [ptr, ec] = std::to_chars(buf, buf + cap, double(v), std::chars_format::general, 6);
                return ec == std::errc{} ? u32(ptr - buf) : 0u;
            },
            [](const char* buf, u32 len, f32& out) -> bool
            {
                double parsed = 0.0;
                auto [ptr, ec] = std::from_chars(buf, buf + len, parsed);
                if (ec == std::errc{} && ptr != buf)
                {
                    out = f32(parsed);
                    return true;
                }
                return false;
            },
            [](f32 v, char* buf, u32 cap) -> u32
            {
                auto [ptr, ec] = std::to_chars(buf, buf + cap, double(v), std::chars_format::fixed, 2);
                return ec == std::errc{} ? u32(ptr - buf) : 0u;
            },
            [](f32 v, f32 dx, f32 spd) -> f32 { return v + dx * spd; });
    }

    bool drag_int(context& ctx, layout_id id, i64& value, f32 speed, i64 minVal, i64 maxVal, sizing width, color accent)
    {
        return drag_value(
            ctx,
            id,
            value,
            speed,
            minVal,
            maxVal,
            width,
            accent,
            [](i64 v, char* buf, u32 cap) -> u32
            {
                auto [ptr, ec] = std::to_chars(buf, buf + cap, static_cast<long long>(v));
                return ec == std::errc{} ? u32(ptr - buf) : 0u;
            },
            [](const char* buf, u32 len, i64& out) -> bool
            {
                long long parsed = 0;
                auto [ptr, ec] = std::from_chars(buf, buf + len, parsed);
                if (ec == std::errc{} && ptr != buf)
                {
                    out = i64(parsed);
                    return true;
                }
                return false;
            },
            [](i64 v, char* buf, u32 cap) -> u32
            {
                auto [ptr, ec] = std::to_chars(buf, buf + cap, static_cast<long long>(v));
                return ec == std::errc{} ? u32(ptr - buf) : 0u;
            },
            [](i64 v, f32 dx, f32 spd) -> i64 { return v + llround(double(dx) * double(spd)); });
    }

    namespace
    {
        void rgb_to_hsv(f32 r, f32 g, f32 b, f32& outH, f32& outS, f32& outV)
        {
            const f32 cMax = max(r, max(g, b));
            const f32 cMin = min(r, min(g, b));
            const f32 delta = cMax - cMin;

            outV = cMax;
            outS = cMax > 1e-6f ? (delta / cMax) : 0.f;

            if (delta <= 1e-6f)
            {
                outH = 0.f;
            }
            else if (cMax == r)
            {
                outH = std::fmod((g - b) / delta, 6.f);
                if (outH < 0.f)
                {
                    outH += 6.f;
                }
                outH /= 6.f;
            }
            else if (cMax == g)
            {
                outH = ((b - r) / delta + 2.f) / 6.f;
            }
            else
            {
                outH = ((r - g) / delta + 4.f) / 6.f;
            }
        }

        void hsv_to_rgb(f32 h, f32 s, f32 v, f32& outR, f32& outG, f32& outB)
        {
            h = h - std::floor(h);
            const f32 h6 = h * 6.f;
            const int sector = int(h6) % 6;
            const f32 f = h6 - std::floor(h6);
            const f32 p = v * (1.f - s);
            const f32 q = v * (1.f - f * s);
            const f32 t = v * (1.f - (1.f - f) * s);

            switch (sector)
            {
            case 0:
                outR = v;
                outG = t;
                outB = p;
                break;
            case 1:
                outR = q;
                outG = v;
                outB = p;
                break;
            case 2:
                outR = p;
                outG = v;
                outB = t;
                break;
            case 3:
                outR = p;
                outG = q;
                outB = v;
                break;
            case 4:
                outR = t;
                outG = p;
                outB = v;
                break;
            default:
                outR = v;
                outG = p;
                outB = q;
                break;
            }
        }

        void format_hex_rgb(f32 r, f32 g, f32 b, char outBuf[8])
        {
            constexpr char hex[] = "0123456789ABCDEF";
            const auto toByte = [](f32 c) -> u8 { return u8(min(max(c, 0.f), 1.f) * 255.f + 0.5f); };
            const u8 rb = toByte(r);
            const u8 gb = toByte(g);
            const u8 bb = toByte(b);
            outBuf[0] = '#';
            outBuf[1] = hex[rb >> 4];
            outBuf[2] = hex[rb & 0xFu];
            outBuf[3] = hex[gb >> 4];
            outBuf[4] = hex[gb & 0xFu];
            outBuf[5] = hex[bb >> 4];
            outBuf[6] = hex[bb & 0xFu];
            outBuf[7] = '\0';
        }
    }

    bool radio_switch(
        context& ctx, layout_id id, span<const hashed_string_view> options, u32& selectedIndex, sizing width)
    {
        if (options.empty())
        {
            return false;
        }

        const theme& t = ctx.get_theme();
        bool changed = false;

        const id_scope scope{ctx, id.value};

        auto row = container_builder{}
                       .id(id)
                       .direction(layout_direction::left_to_right)
                       .width(width)
                       .height(fixed_size(24.f))
                       .background_color(t.frameBg)
                       .border_color(t.border)
                       .border_width(1.f)
                       .corner_radius(4.f)
                       .padding({2.f, 2.f, 2.f, 2.f})
                       .gap(0.f)
                       .clip_children(true)
                       .build(ctx.get_layout());

        const f32 itemWidthPct = 1.f / f32(options.size());

        for (u32 i = 0; i < u32(options.size()); ++i)
        {
            ctx.push_id(i);
            const layout_id btnId = ctx.make_id("seg");
            const bool selected = selectedIndex == i;
            const bool hov = ctx.is_hovered(btnId);

            const color bg = selected ? color{t.accent.r, t.accent.g, t.accent.b, hov ? 0.30f : 0.22f}
                                      : (hov ? t.frameBgHovered : color{0.f, 0.f, 0.f, 0.f});
            const color border =
                selected ? color{t.accent.r, t.accent.g, t.accent.b, 0.55f} : color{0.f, 0.f, 0.f, 0.f};

            {
                auto btn = container_builder{}
                               .id(btnId)
                               .direction(layout_direction::left_to_right)
                               .width(percent_size(itemWidthPct))
                               .height(percent_size(1.f))
                               .background_color(bg)
                               .border_color(border)
                               .border_width(selected ? 1.f : 0.f)
                               .corner_radius(3.f)
                               .padding({4.f, 4.f, 0.f, 0.f})
                               .align_x(alignment_x::center)
                               .align_y(alignment_y::center)
                               .clip_children(true)
                               .build(ctx.get_layout());

                label(ctx, {}, options[i], {.textColor = selected ? t.text : t.textDisabled});
            }

            if (!ctx.is_disabled() && ctx.was_clicked(btnId) && selectedIndex != i)
            {
                selectedIndex = i;
                changed = true;
            }

            ctx.pop_id();
        }

        return changed;
    }

    bool color_edit3(context& ctx, layout_id id, f32 rgb[3])
    {
        const theme& t = ctx.get_theme();
        const bool hovered = ctx.is_hovered(id);

        char hexBuf[8]{};
        format_hex_rgb(rgb[0], rgb[1], rgb[2], hexBuf);

        {
            auto bar = container_builder{}
                           .id(id)
                           .direction(layout_direction::left_to_right)
                           .width(percent_size(1.f))
                           .height(fixed_size(22.f))
                           .background_color(hovered ? t.frameBgHovered : t.frameBg)
                           .corner_radius(t.cornerRadius)
                           .border_color(hovered ? t.accent : t.border)
                           .border_width(1.f)
                           .padding({4.f, 6.f, 0.f, 0.f})
                           .gap(8.f)
                           .align_y(alignment_y::center)
                           .build(ctx.get_layout());

            const container_descriptor swatchDesc{
                .width = fixed_size(32.f),
                .height = fixed_size(14.f),
                .backgroundColor = {rgb[0], rgb[1], rgb[2], 1.f},
                .cornerRadius = vec4::splat(2.f),
                .borderColor = {1.f, 1.f, 1.f, 0.20f},
                .borderWidth = 1.f,
            };
            ui::begin_container(ctx.get_layout(), swatchDesc);
            ui::end_container(ctx.get_layout());

            label(ctx, {}, hashed_string_view{string_view{hexBuf, 7}});
        }

        const id_scope scope{ctx, id.value};
        const layout_id popupId = ctx.make_id("popup");
        const layout_id svId = ctx.make_id("sv");
        const layout_id hueId = ctx.make_id("hue");
        const layout_id rId = ctx.make_id("r");
        const layout_id gId = ctx.make_id("g");
        const layout_id bId = ctx.make_id("b");

        if (!ctx.is_disabled() && ctx.was_clicked(id))
        {
            open_popup(ctx, popupId);
        }

        bool changed = false;
        rect barRect{};
        vec2 popupPos{};
        if (ctx.get_last_frame_rect(id, barRect))
        {
            popupPos = {barRect.x, barRect.y + barRect.height + 4.f};
        }

        if (begin_popup(ctx, popupId, popupPos))
        {
            auto& lastPickerId = context_access::get(ctx).colorPickerId;
            auto& savedHue = context_access::get(ctx).colorPickerHue;

            f32 h = 0.f;
            f32 s = 0.f;
            f32 v = 0.f;
            rgb_to_hsv(rgb[0], rgb[1], rgb[2], h, s, v);

            if (lastPickerId == id && (s <= 1e-4f || v <= 1e-4f))
            {
                h = savedHue;
            }
            else
            {
                lastPickerId = id;
                savedHue = h;
            }

            constexpr f32 svW = 200.f;
            constexpr f32 svH = 160.f;
            constexpr f32 hueW = 16.f;
            constexpr f32 totalW = svW + 10.f + hueW;

            {
                auto popupBody = container_builder{}
                                     .direction(layout_direction::top_to_bottom)
                                     .width(fixed_size(totalW))
                                     .height(fit_size())
                                     .padding({4.f, 4.f, 4.f, 4.f})
                                     .gap(8.f)
                                     .build(ctx.get_layout());

                // Top row: smooth GPU-rendered 2D SV picker + vertical Hue bar
                {
                    auto pickerRow = container_builder{}
                                         .direction(layout_direction::left_to_right)
                                         .width(percent_size(1.f))
                                         .height(fixed_size(svH))
                                         .gap(10.f)
                                         .build(ctx.get_layout());

                    // SV square
                    {
                        auto svBox = container_builder{}
                                         .id(svId)
                                         .width(fixed_size(svW))
                                         .height(fixed_size(svH))
                                         .build(ctx.get_layout());

                        rect svRect{};
                        if (ctx.get_last_frame_rect(svId, svRect))
                        {
                            if (!ctx.is_disabled() && ctx.is_active(svId) && ctx.mouse_down_this_frame(mouse_key::left))
                            {
                                const vec2 mp = ctx.mouse_position();
                                s = min(max((mp.x - svRect.x) / max(svRect.width, 1.f), 0.f), 1.f);
                                v = min(max(1.f - (mp.y - svRect.y) / max(svRect.height, 1.f), 0.f), 1.f);
                                hsv_to_rgb(h, s, v, rgb[0], rgb[1], rgb[2]);
                                changed = true;
                            }

                            f32 hueR = 1.f;
                            f32 hueG = 0.f;
                            f32 hueB = 0.f;
                            hsv_to_rgb(h, 1.f, 1.f, hueR, hueG, hueB);

                            // Horizontal White -> Hue gradient, then vertical Transparent -> Black gradient
                            draw_command svHoriz{};
                            svHoriz.kind = draw_command_kind::gradient_rect_h;
                            svHoriz.fill = {1.f, 1.f, 1.f, 1.f};
                            svHoriz.rect = {
                                .bounds = svRect,
                                .cornerRadius = vec4::splat(4.f),
                                .borderColor = {hueR, hueG, hueB, 1.f},
                                .borderWidth = 0.f,
                            };
                            ctx.add_draw_command(svHoriz, &svRect);

                            draw_command svVert{};
                            svVert.kind = draw_command_kind::gradient_rect_v;
                            svVert.fill = {0.f, 0.f, 0.f, 0.f};
                            svVert.rect = {
                                .bounds = svRect,
                                .cornerRadius = vec4::splat(4.f),
                                .borderColor = {0.f, 0.f, 0.f, 1.f},
                                .borderWidth = 0.f,
                            };
                            ctx.add_draw_command(svVert, &svRect);

                            draw_command svBorder{};
                            svBorder.kind = draw_command_kind::rect;
                            svBorder.fill = {0.f, 0.f, 0.f, 0.f};
                            svBorder.rect = {
                                .bounds = svRect,
                                .cornerRadius = vec4::splat(4.f),
                                .borderColor = t.border,
                                .borderWidth = 1.f,
                            };
                            ctx.add_draw_command(svBorder, &svRect);

                            // Double-ring crosshair marker (dark outer + white inner for contrast on any color)
                            const f32 cx = svRect.x + s * svRect.width;
                            const f32 cy = svRect.y + (1.f - v) * svRect.height;

                            draw_command outerRing{};
                            outerRing.kind = draw_command_kind::rect;
                            outerRing.fill = {0.f, 0.f, 0.f, 0.f};
                            outerRing.rect = {
                                .bounds = {cx - 6.f, cy - 6.f, 12.f, 12.f},
                                .cornerRadius = vec4::splat(6.f),
                                .borderColor = {0.f, 0.f, 0.f, 0.75f},
                                .borderWidth = 1.5f,
                            };
                            ctx.add_draw_command(outerRing, &svRect);

                            draw_command innerRing{};
                            innerRing.kind = draw_command_kind::rect;
                            innerRing.fill = {rgb[0], rgb[1], rgb[2], 1.f};
                            innerRing.rect = {
                                .bounds = {cx - 4.5f, cy - 4.5f, 9.f, 9.f},
                                .cornerRadius = vec4::splat(4.5f),
                                .borderColor = {1.f, 1.f, 1.f, 1.f},
                                .borderWidth = 1.5f,
                            };
                            ctx.add_draw_command(innerRing, &svRect);
                        }
                    }

                    // Vertical Hue bar
                    {
                        auto hueBox = container_builder{}
                                          .id(hueId)
                                          .width(fixed_size(hueW))
                                          .height(fixed_size(svH))
                                          .build(ctx.get_layout());

                        rect hueRect{};
                        if (ctx.get_last_frame_rect(hueId, hueRect))
                        {
                            if (!ctx.is_disabled() && ctx.is_active(hueId) &&
                                ctx.mouse_down_this_frame(mouse_key::left))
                            {
                                const vec2 mp = ctx.mouse_position();
                                h = min(max((mp.y - hueRect.y) / max(hueRect.height, 1.f), 0.f), 0.9999f);
                                savedHue = h;
                                hsv_to_rgb(h, s, v, rgb[0], rgb[1], rgb[2]);
                                changed = true;
                            }

                            constexpr color hueStops[7] = {
                                {1.f, 0.f, 0.f, 1.f},
                                {1.f, 1.f, 0.f, 1.f},
                                {0.f, 1.f, 0.f, 1.f},
                                {0.f, 1.f, 1.f, 1.f},
                                {0.f, 0.f, 1.f, 1.f},
                                {1.f, 0.f, 1.f, 1.f},
                                {1.f, 0.f, 0.f, 1.f},
                            };

                            const f32 segH = hueRect.height / 6.f;
                            for (u32 i = 0; i < 6; ++i)
                            {
                                const vec4 cr = (i == 0) ? vec4{4.f, 4.f, 0.f, 0.f}
                                    : (i == 5)           ? vec4{0.f, 0.f, 4.f, 4.f}
                                                         : vec4::splat(0.f);
                                draw_command seg{};
                                seg.kind = draw_command_kind::gradient_rect_v;
                                seg.fill = hueStops[i];
                                seg.rect = {
                                    .bounds = {hueRect.x, hueRect.y + f32(i) * segH, hueRect.width, segH + 0.5f},
                                    .cornerRadius = cr,
                                    .borderColor = hueStops[i + 1],
                                    .borderWidth = 0.f,
                                };
                                ctx.add_draw_command(seg, &hueRect);
                            }

                            draw_command hueBorder{};
                            hueBorder.kind = draw_command_kind::rect;
                            hueBorder.fill = {0.f, 0.f, 0.f, 0.f};
                            hueBorder.rect = {
                                .bounds = hueRect,
                                .cornerRadius = vec4::splat(4.f),
                                .borderColor = t.border,
                                .borderWidth = 1.f,
                            };
                            ctx.add_draw_command(hueBorder, &hueRect);

                            const f32 hy = hueRect.y + h * hueRect.height;
                            draw_command marker{};
                            marker.kind = draw_command_kind::rect;
                            marker.fill = {1.f, 1.f, 1.f, 1.f};
                            marker.rect = {
                                .bounds = {hueRect.x - 1.f, hy - 2.5f, hueRect.width + 2.f, 5.f},
                                .cornerRadius = vec4::splat(2.5f),
                                .borderColor = {0.f, 0.f, 0.f, 0.75f},
                                .borderWidth = 1.f,
                            };
                            ctx.add_draw_command(marker);
                        }
                    }
                }

                // Bottom row: R / G / B drag_floats
                {
                    auto rgbRow = container_builder{}
                                      .direction(layout_direction::left_to_right)
                                      .width(percent_size(1.f))
                                      .height(fit_size())
                                      .gap(4.f)
                                      .build(ctx.get_layout());

                    changed |= drag_float(ctx,
                        rId,
                        rgb[0],
                        0.005f,
                        0.f,
                        1.f,
                        percent_size(0.333f),
                        {0.85f, 0.25f, 0.25f, 1.f});
                    changed |= drag_float(ctx,
                        gId,
                        rgb[1],
                        0.005f,
                        0.f,
                        1.f,
                        percent_size(0.333f),
                        {0.25f, 0.78f, 0.35f, 1.f});
                    changed |= drag_float(ctx,
                        bId,
                        rgb[2],
                        0.005f,
                        0.f,
                        1.f,
                        percent_size(0.334f),
                        {0.25f, 0.50f, 0.90f, 1.f});
                }
            }

            end_popup(ctx);
        }

        return changed;
    }

    bool begin_table(context& ctx, layout_id id, u32 columnCount)
    {
        if (columnCount == 0)
        {
            return false;
        }

        auto& ts = context_access::get(ctx).vp->tableStack.emplace_back();
        ts.id = id;
        ts.columns.resize(columnCount);
        ts.currentRow = 0;
        ts.currentCol = -1;
        ts.rowOpen = false;
        ts.cellOpen = false;

        const theme& t = ctx.get_theme();
        const container_descriptor desc{
            .elementId = id,
            .direction = layout_direction::top_to_bottom,
            .width = percent_size(1.f),
            .height = fit_size(),
            .backgroundColor = t.panelBg,
            .borderColor = t.border,
            .borderWidth = 1.f,
            .childGap = 0.f,
        };

        ui::begin_container(ctx.get_layout(), desc);
        return true;
    }

    void table_setup_column(context& ctx, u32 colIndex, hashed_string_view labelText, f32 widthWeight, f32 fixedWidth)
    {
        if (context_access::get(ctx).vp->tableStack.empty())
        {
            return;
        }

        auto& ts = context_access::get(ctx).vp->tableStack.back();
        if (colIndex < ts.columns.size())
        {
            ts.columns[colIndex] = {labelText, widthWeight > 0.f ? widthWeight : 1.f, fixedWidth};
        }
    }

    void table_headers_row(context& ctx)
    {
        if (context_access::get(ctx).vp->tableStack.empty())
        {
            return;
        }

        auto& ts = context_access::get(ctx).vp->tableStack.back();
        table_next_row(ctx);

        const theme& t = ctx.get_theme();
        const font_state currentFont = resolve_font(ctx, {}, 0);

        for (u32 c = 0; c < ts.columns.size(); ++c)
        {
            table_set_column_index(ctx, c);
            add_text(ctx.get_layout(),
                {
                    .text = ts.columns[c].label,
                    .color = t.textDisabled,
                    .font = currentFont.font,
                    .fontSize = currentFont.fontSize,
                });
        }
    }

    void table_next_row(context& ctx)
    {
        if (context_access::get(ctx).vp->tableStack.empty())
        {
            return;
        }

        auto& ts = context_access::get(ctx).vp->tableStack.back();
        if (ts.cellOpen)
        {
            ui::end_container(ctx.get_layout());
            ts.cellOpen = false;
        }
        if (ts.rowOpen)
        {
            ui::end_container(ctx.get_layout());
            ts.rowOpen = false;
        }

        const theme& t = ctx.get_theme();
        const bool alt = (ts.currentRow % 2u) == 1u;

        const container_descriptor rowDesc{
            .direction = layout_direction::left_to_right,
            .width = percent_size(1.f),
            .height = fit_size(),
            .backgroundColor = alt ? t.rowAltBg : t.panelBg,
            .padding = {4.f, 4.f, 3.f, 3.f},
            .alignment = alignment::center_left(),
        };

        ui::begin_container(ctx.get_layout(), rowDesc);
        ts.rowOpen = true;
        ts.currentCol = -1;
        ++ts.currentRow;
    }

    void table_set_column_index(context& ctx, u32 colIndex)
    {
        if (context_access::get(ctx).vp->tableStack.empty())
        {
            return;
        }

        auto& ts = context_access::get(ctx).vp->tableStack.back();
        if (colIndex >= ts.columns.size())
        {
            return;
        }

        if (ts.cellOpen)
        {
            ui::end_container(ctx.get_layout());
            ts.cellOpen = false;
        }

        f32 totalWeight = 0.f;
        for (const auto& col : ts.columns)
        {
            if (col.fixedWidth <= 0.f)
            {
                totalWeight += col.widthWeight;
            }
        }

        const auto& col = ts.columns[colIndex];
        const sizing colWidth = col.fixedWidth > 0.f
            ? fixed_size(col.fixedWidth)
            : percent_size(totalWeight > 0.f ? (col.widthWeight / totalWeight) : (1.f / f32(ts.columns.size())));

        const container_descriptor cellDesc{
            .direction = layout_direction::left_to_right,
            .width = colWidth,
            .height = fit_size(),
            .padding = {6.f, 6.f, 2.f, 2.f},
            .alignment = alignment::center_left(),
            .clipChildren = true,
        };

        ui::begin_container(ctx.get_layout(), cellDesc);
        ts.cellOpen = true;
        ts.currentCol = i32(colIndex);
    }

    void end_table(context& ctx)
    {
        if (context_access::get(ctx).vp->tableStack.empty())
        {
            return;
        }

        auto& ts = context_access::get(ctx).vp->tableStack.back();
        if (ts.cellOpen)
        {
            ui::end_container(ctx.get_layout());
        }
        if (ts.rowOpen)
        {
            ui::end_container(ctx.get_layout());
        }

        ui::end_container(ctx.get_layout());
        context_access::get(ctx).vp->tableStack.pop_back();
    }

    bool button(context& ctx, layout_id id, hashed_string_view label, const button_style& style)
    {
        const bool active = ctx.is_active(id);

        const bool hovered = ctx.is_hovered(id);
        const color bg = active ? style.activeColor : (hovered ? style.hoverColor : style.idleColor);

        const container_descriptor desc{
            .elementId = id,
            .direction = layout_direction::left_to_right,
            .width = style.width,
            .height = style.height,
            .backgroundColor = bg,
            .cornerRadius = vec4::splat(style.cornerRadius),
            .padding = style.padding,
            .alignment = alignment::center(),
        };

        ui::begin_container(ctx.get_layout(), desc);

        const font_state currentFont = resolve_font(ctx, style.font, style.fontSize);

        add_text(ctx.get_layout(),
            {
                .text = label,
                .color = style.textColor,
                .font = currentFont.font,
                .fontSize = currentFont.fontSize,
            });

        ui::end_container(ctx.get_layout());

        return ctx.was_clicked(id);
    }

    void label(context& ctx, layout_id id, hashed_string_view text, const label_style& style)
    {
        const container_descriptor desc{
            .elementId = id,
            .direction = style.wrap ? layout_direction::top_to_bottom : layout_direction::left_to_right,
            .width = style.width,
            .height = style.height,
            .backgroundColor = style.backgroundColor,
            .childGap = style.wrap ? 1.f : 0.f,
            .padding = style.padding,
        };

        ui::begin_container(ctx.get_layout(), desc);

        const font_state currentFont = resolve_font(ctx, style.font, style.fontSize);

        char stackTrunc[256];
        string_builder heapTrunc;
        hashed_string_view shown = text;

        rect lastRect{};
        if (style.wrap && id != layout_id{} && ctx.get_last_frame_rect(id, lastRect) && lastRect.width > 8.f)
        {
            const f32 maxW = lastRect.width - style.padding.left - style.padding.right;
            dynamic_array<string_view> wrappedLines;
            wrap_text_lines(ctx.get_layout(), text, currentFont.font, currentFont.fontSize, maxW, wrappedLines);
            for (const string_view line : wrappedLines)
            {
                add_text(ctx.get_layout(),
                    {
                        .text = hashed_string_view{line},
                        .color = style.textColor,
                        .font = currentFont.font,
                        .fontSize = currentFont.fontSize,
                    });
            }
            ui::end_container(ctx.get_layout());
            return;
        }

        if (style.ellipsis && id != layout_id{} && ctx.get_last_frame_rect(id, lastRect) && lastRect.width > 8.f)
        {
            const f32 maxW = lastRect.width - style.padding.left - style.padding.right;
            const string_view full = text;

            if (measure_text_width(ctx.get_layout(), full, currentFont.font, currentFont.fontSize) > maxW)
            {
                const f32 dotsW = measure_text_width(ctx.get_layout(), "...", currentFont.font, currentFont.fontSize);
                const f32 budget = max(0.f, maxW - dotsW);

                usize lo = 0;
                usize hi = full.size();
                while (lo < hi)
                {
                    usize mid = lo + (hi - lo + 1) / 2;
                    while (mid > lo && (u8(full[mid]) & 0xC0u) == 0x80u)
                    {
                        --mid;
                    }
                    if (mid == lo)
                    {
                        break;
                    }
                    if (measure_text_width(ctx.get_layout(),
                            full.substr(0, mid),
                            currentFont.font,
                            currentFont.fontSize) <= budget)
                    {
                        lo = mid;
                    }
                    else
                    {
                        hi = mid - 1;
                    }
                }

                if (lo + 3 <= sizeof(stackTrunc))
                {
                    if (lo > 0)
                    {
                        std::memcpy(stackTrunc, full.data(), lo);
                    }
                    std::memcpy(stackTrunc + lo, "...", 3);
                    shown = hashed_string_view{string_view{stackTrunc, lo + 3}};
                }
                else
                {
                    heapTrunc.append(full.substr(0, lo)).append("...");
                    shown = heapTrunc.as<hashed_string_view>();
                }
            }
        }

        add_text(ctx.get_layout(),
            {
                .text = shown,
                .color = style.textColor,
                .font = currentFont.font,
                .fontSize = currentFont.fontSize,
            });

        ui::end_container(ctx.get_layout());
    }

    void rich_label(context& ctx, layout_id id, span<const text_span> spans, const label_style& style)
    {
        const container_descriptor desc{
            .elementId = id,
            .direction = layout_direction::left_to_right,
            .width = style.width,
            .height = style.height,
            .backgroundColor = style.backgroundColor,
            .padding = style.padding,
        };

        ui::begin_container(ctx.get_layout(), desc);

        const font_state currentFont = resolve_font(ctx, style.font, style.fontSize);

        add_rich_text(ctx.get_layout(),
            {
                .spans = spans,
                .defaultFont = currentFont.font,
                .fontSize = currentFont.fontSize,
            });

        ui::end_container(ctx.get_layout());
    }

    bool checkbox(context& ctx, layout_id id, bool& checked, hashed_string_view text, const checkbox_style& style)
    {
        constexpr f32 gap = 8.f;

        const theme& t = ctx.get_theme();

        const auto container = container_builder{}
                                   .id(id)
                                   .width(fit_size())
                                   .height(fit_size())
                                   .gap(gap)
                                   .align_y(alignment_y::center)
                                   .build(ctx.get_layout());

        {
            const auto box = container_builder{}
                                 .width(fixed_size(style.boxSize))
                                 .height(fixed_size(style.boxSize))
                                 .background_color(checked ? t.accent : style.boxColor)
                                 .corner_radius(style.cornerRadius)
                                 .border_color(checked ? t.accent : t.border)
                                 .border_width(1.f)
                                 .align(alignment::center())
                                 .build(ctx.get_layout());

            if (checked)
            {
                add_icon(ctx.get_layout(),
                    {
                        .icon = ctx.get_builtin_icons().checkmark,
                        .color = style.checkColor,
                        .size = style.boxSize,
                        .thickness = max(1.5f, style.boxSize * 0.11f),
                    });
            }
        }

        const font_state currentFont = resolve_font(ctx, style.font, style.fontSize);

        add_text(ctx.get_layout(),
            {
                .text = text,
                .color = style.textColor,
                .font = currentFont.font,
                .fontSize = currentFont.fontSize,
            });

        const bool wasClicked = ctx.was_clicked(id);

        if (wasClicked)
        {
            checked = !checked;
        }

        return wasClicked;
    }

    bool radio_button(context& ctx, layout_id id, bool& selected, hashed_string_view text, const radio_style& style)
    {
        const auto container = container_builder{}
                                   .id(id)
                                   .width(fit_size())
                                   .height(fit_size())
                                   .direction(layout_direction::left_to_right)
                                   .gap(style.gap)
                                   .align_y(alignment_y::center)
                                   .build(ctx.get_layout());

        {
            const auto box = container_builder{}
                                 .width(fixed_size(style.boxSize))
                                 .height(fixed_size(style.boxSize))
                                 .background_color(selected ? style.checkColor : style.boxColor)
                                 .corner_radius(style.boxSize * 0.5f)
                                 .align(alignment::center())
                                 .build(ctx.get_layout());

            if (selected)
            {
                const auto dot = container_builder{}
                                     .width(percent_size(0.45f))
                                     .height(percent_size(0.45f))
                                     .background_color(style.boxColor)
                                     .corner_radius(style.boxSize * 0.25f)
                                     .build(ctx.get_layout());
            }
        }

        const font_state currentFont = resolve_font(ctx, style.font, style.fontSize);

        add_text(ctx.get_layout(),
            {
                .text = text,
                .color = style.textColor,
                .font = currentFont.font,
                .fontSize = currentFont.fontSize,
            });

        const bool wasClicked = ctx.was_clicked(id);

        if (wasClicked && !selected)
        {
            selected = true;
            return true;
        }

        return false;
    }

    radio_group_builder::radio_group_builder(context& ctx, layout_id& selected, const radio_style& style) :
        m_ctx{&ctx}, m_selected{&selected}, m_style{style}
    {
    }

    bool radio_group_builder::add_option(layout_id optionId, hashed_string_view text)
    {
        bool selected = *m_selected == optionId;

        if (radio_button(*m_ctx, optionId, selected, text, m_style))
        {
            *m_selected = optionId;
            return true;
        }

        return false;
    }

    combo_box_builder::combo_box_builder(
        context& ctx, layout_id id, hashed_string_view headerText, const combo_style& style) :
        m_ctx{&ctx}, m_id{id}, m_style{style}, m_open{ctx.is_popup_open(id)}
    {
        const bool headerActive = ctx.is_active(id);
        const bool headerHovered = ctx.is_hovered(id);
        const color hdrBg = headerActive ? style.activeColor : (headerHovered ? style.hoverColor : style.idleColor);
        const color hdrBorder = (m_open && style.openBorderColor.a > 0.f) ? style.openBorderColor : style.borderColor;
        const color baseChevron = style.chevronColor.a > 0.f ? style.chevronColor : style.textColor;
        const color chevronCol =
            ((headerHovered || m_open) && style.chevronHoverColor.a > 0.f) ? style.chevronHoverColor : baseChevron;

        // Reserve space for the floating right-aligned chevron so header text never overlaps it.
        padding hdrPadding = style.padding;
        hdrPadding.right += 16.f;

        const container_descriptor desc{
            .elementId = id,
            .direction = layout_direction::left_to_right,
            .width = style.width,
            .height = style.height,
            .backgroundColor = hdrBg,
            .cornerRadius = vec4::splat(style.cornerRadius),
            .borderColor = hdrBorder,
            .borderWidth = style.borderWidth,
            .childGap = 0.f,
            .padding = hdrPadding,
            .alignment = alignment::center_left(),
        };

        ui::begin_container(ctx.get_layout(), desc);

        const font_state currentFont = resolve_font(ctx, style.font, style.fontSize);

        {
            const auto textClip = container_builder{}
                                      .direction(layout_direction::left_to_right)
                                      .width(fill_size())
                                      .height(fit_size())
                                      .align(alignment::center_left())
                                      .clip_children(true)
                                      .build(ctx.get_layout());

            add_text(ctx.get_layout(),
                {
                    .text = headerText,
                    .color = style.textColor,
                    .font = currentFont.font,
                    .fontSize = currentFont.fontSize,
                });
        }

        {
            const auto iconBox = container_builder{}
                                     .width(fixed_size(10.f))
                                     .height(fixed_size(10.f))
                                     .align(alignment::center())
                                     .floating({
                                         .anchorPoint = alignment::center_right(),
                                         .selfPoint = alignment::center_right(),
                                         .offset = {-style.padding.right, 0.f},
                                     })
                                     .build(ctx.get_layout());

            add_icon(ctx.get_layout(),
                {
                    .icon = ctx.get_builtin_icons().chevronDown,
                    .color = chevronCol,
                    .size = 10.f,
                    .halfSize = 3.5f,
                    .thickness = 1.5f,
                });
        }

        if (ctx.was_clicked(id))
        {
            m_open = !m_open;
        }

        m_popupOpen = m_open;

        if (m_popupOpen)
        {
            // Make the popup at least as wide as the combo box itself, while allowing it to grow
            // to fit longer item labels without clipping.
            f32 minPopupWidth = 0.f;

            if (style.width.kind == sizing_kind::fixed)
            {
                minPopupWidth = style.width.sizing.fixed.size;
            }
            else
            {
                rect hdrRect{};

                if (ctx.get_last_frame_rect(id, hdrRect) && hdrRect.width > 0.f)
                {
                    minPopupWidth = hdrRect.width;
                }
            }

            const sizing popupWidth = fit_size(minPopupWidth, 0.f);

            const container_descriptor popupDesc{
                .direction = layout_direction::top_to_bottom,
                .width = popupWidth,
                .height = fit_size(),
                .backgroundColor = style.popupColor,
                .cornerRadius = vec4::splat(style.cornerRadius),
                .borderColor = style.popupBorderColor,
                .borderWidth = style.popupBorderWidth,
                .childGap = style.itemGap,
                .padding = {style.popupPadding, style.popupPadding, style.popupPadding, style.popupPadding},
                .floating =
                    floating_config{
                        .anchorId = id,
                        .anchorPoint = style.popupAnchorPoint,
                        .selfPoint = style.popupSelfPoint,
                        .offset = style.popupOffset,
                        .layer = draw_layer::popup,
                        .ignoreParentClip = true,
                    },
                .isFloating = true,
            };

            ui::begin_container(ctx.get_layout(), popupDesc);
        }
    }

    bool combo_box_builder::add_item(layout_id itemId, hashed_string_view text, bool selected)
    {
        bool clicked = false;

        if (m_popupOpen)
        {
            const color selectedColor =
                m_style.selectedItemColor.a > 0.f ? m_style.selectedItemColor : m_style.popupHoverColor;
            const button_style itemButtonStyle{
                .idleColor = selected ? selectedColor : m_style.popupColor,
                .hoverColor = m_style.popupHoverColor,
                .activeColor = m_style.popupHoverColor,
                .textColor = m_style.popupTextColor,
                .cornerRadius = m_style.cornerRadius,
                .padding = m_style.padding,
                .width = fill_size(),
                .font = m_style.font,
                .fontSize = m_style.fontSize,
            };

            if (button(*m_ctx, itemId, text, itemButtonStyle))
            {
                m_anyItemClicked = true;
                m_open = false;
                clicked = true;
            }
        }

        return clicked;
    }

    combo_box_builder::~combo_box_builder()
    {
        if (!m_ctx)
        {
            return;
        }

        if (m_popupOpen)
        {
            end_container(m_ctx->get_layout());
        }

        if (m_open && !m_anyItemClicked && m_ctx->mouse_released_this_frame(mouse_key::left) &&
            !m_ctx->was_clicked(m_id))
        {
            m_open = false;
        }

        m_ctx->set_popup_open(m_id, m_open);

        end_container(m_ctx->get_layout());
    }

    bool slider(context& ctx, layout_id id, f32& value, const slider_style& style, f32 min, f32 max)
    {
        const f32 range = max - min;
        const f32 t = range > 0.f ? (value - min) / range : 0.f;
        const f32 clampedT = t < 0.f ? 0.f : (t > 1.f ? 1.f : t);

        constexpr f32 thinBarHeight = 7.f;
        constexpr f32 thinBarRadius = thinBarHeight * 0.5f;

        const auto track = container_builder{}
                               .id(id)
                               .width(style.width)
                               .height(fixed_size(style.trackHeight))
                               .direction(layout_direction::left_to_right)
                               .align_y(alignment_y::center)
                               .build(ctx.get_layout());

        {
            const auto trackBg = container_builder{}
                                     .width(percent_size(1.f))
                                     .height(fixed_size(thinBarHeight))
                                     .background_color(style.trackColor)
                                     .corner_radius(thinBarRadius)
                                     .build(ctx.get_layout());
        }

        {
            const auto fillBar = container_builder{}
                                     .width(percent_size(clampedT))
                                     .height(fixed_size(thinBarHeight))
                                     .background_color(style.fillColor)
                                     .corner_radius(thinBarRadius)
                                     .floating(floating_config{
                                         .anchorPoint = alignment::center_left(),
                                         .selfPoint = alignment::center_left(),
                                         .offset = {},
                                     })
                                     .build(ctx.get_layout());
        }

        {
            const auto handleWrapper = container_builder{}
                                           .width(percent_size(clampedT))
                                           .height(percent_size(1.f))
                                           .floating({
                                               .anchorPoint = alignment::center_left(),
                                               .selfPoint = alignment::center_left(),
                                               .offset = {},
                                               .localOffset = 2,
                                           })
                                           .direction(layout_direction::left_to_right)
                                           .align_x(alignment_x::right)
                                           .align_y(alignment_y::center)
                                           .build(ctx.get_layout());

            const auto handle = container_builder{}
                                    .width(fixed_size(style.handleSize))
                                    .height(fixed_size(style.handleSize))
                                    .background_color(style.handleColor)
                                    .corner_radius(style.handleSize * 0.5f)
                                    .build(ctx.get_layout());
        }

        bool changed = false;

        if (ctx.is_active(id))
        {
            rect trackRect{};

            if (ctx.get_last_frame_rect(id, trackRect))
            {
                const f32 localX = ctx.mouse_position().x - trackRect.x;
                const f32 newT = localX / (trackRect.width > 1e-3f ? trackRect.width : 1e-3f);
                const f32 newClampedT = newT < 0.f ? 0.f : (newT > 1.f ? 1.f : newT);
                const f32 newValue = min + newClampedT * range;

                if (newValue != value)
                {
                    value = newValue;
                    changed = true;
                }
            }
        }

        return changed;
    }

    text_input_result text_input(context& ctx,
        layout_id id,
        char* buffer,
        u32& length,
        u32 capacity,
        hashed_string_view placeholder,
        const text_input_style& style)
    {
        auto& state = context_access::get(ctx).textInputs[id];
        bool changed = false;
        bool submitted = false;
        bool cancelled = false;

        if (state.cursor > length)
        {
            state.cursor = length;
        }

        rect boxRect{};
        const bool hasBoxRect = ctx.get_last_frame_rect(id, boxRect);

        const bool disabled = ctx.is_disabled();

        if (disabled)
        {
            state.focused = false;
            state.selectAll = false;
        }

        if (!disabled && ctx.is_hovered(id))
        {
            ctx.set_cursor(cursor_shape::ibeam);
        }

        if (!disabled && ctx.mouse_clicked_this_frame(mouse_key::left))
        {
            if (ctx.pressed_id() == id)
            {
                state.focused = true;
                state.selectAll = false;
                state.cursor = length;
                state.blinkTimer = 0.f;
            }
            else if (state.focused)
            {
                state.focused = false;
                state.selectAll = false;
            }
        }

        if (state.focused)
        {
            ctx.set_want_capture_keyboard(true);
            state.blinkTimer += ctx.dt_seconds();
            if (state.blinkTimer >= 1.06f)
            {
                state.blinkTimer -= 1.06f;
            }

            const bool primaryMod = ctx.primary_mod_down();
            const bool shiftMod = ctx.key_down(keyboard_key::left_shift) || ctx.key_down(keyboard_key::right_shift);

            auto makeSnapshot = [&]() -> text_input_state::snapshot
            {
                text_input_state::snapshot snap;
                snap.text.resize_default(length);
                if (length > 0)
                {
                    std::memcpy(snap.text.data(), buffer, length);
                }
                snap.cursor = state.cursor;
                return snap;
            };

            auto pushUndo = [&]()
            {
                constexpr usize maxUndo = 64;
                if (state.undoStack.size() >= maxUndo)
                {
                    state.undoStack.erase(state.undoStack.begin());
                }
                state.undoStack.push_back(makeSnapshot());
                state.redoStack.clear();
            };

            auto applySnapshot = [&](const text_input_state::snapshot& snap)
            {
                const u32 copyLen = min(u32(snap.text.size()), capacity);
                if (copyLen > 0)
                {
                    std::memcpy(buffer, snap.text.data(), copyLen);
                }
                length = copyLen;
                state.cursor = min(snap.cursor, length);
                state.selectAll = false;
                state.blinkTimer = 0.f;
                changed = true;
            };

            if (ctx.key_pressed_this_frame(keyboard_key::escape))
            {
                state.focused = false;
                state.selectAll = false;
                cancelled = true;
            }
            else if (ctx.key_pressed_this_frame(keyboard_key::enter))
            {
                state.focused = false;
                state.selectAll = false;
                submitted = true;
            }
            else if (primaryMod && !shiftMod && ctx.key_pressed_this_frame(keyboard_key::z))
            {
                if (!state.undoStack.empty())
                {
                    state.redoStack.push_back(makeSnapshot());
                    const auto snap = std::move(state.undoStack.back());
                    state.undoStack.pop_back();
                    applySnapshot(snap);
                }
            }
            else if ((primaryMod && ctx.key_pressed_this_frame(keyboard_key::y)) ||
                (primaryMod && shiftMod && ctx.key_pressed_this_frame(keyboard_key::z)))
            {
                if (!state.redoStack.empty())
                {
                    state.undoStack.push_back(makeSnapshot());
                    const auto snap = std::move(state.redoStack.back());
                    state.redoStack.pop_back();
                    applySnapshot(snap);
                }
            }
            else if (primaryMod && ctx.key_pressed_this_frame(keyboard_key::a))
            {
                state.selectAll = (length > 0u);
                state.cursor = length;
                state.blinkTimer = 0.f;
            }
            else if (primaryMod && ctx.key_pressed_this_frame(keyboard_key::c))
            {
                if (length > 0u)
                {
                    ctx.set_clipboard_text({buffer, length});
                }
            }
            else if (primaryMod && ctx.key_pressed_this_frame(keyboard_key::x))
            {
                if (length > 0u)
                {
                    pushUndo();
                    ctx.set_clipboard_text({buffer, length});
                    length = 0u;
                    state.cursor = 0u;
                    state.selectAll = false;
                    changed = true;
                }
            }
            else if (primaryMod && ctx.key_pressed_this_frame(keyboard_key::v))
            {
                const string_view clip = ctx.get_clipboard_text();
                if (!clip.empty())
                {
                    pushUndo();
                    if (state.selectAll)
                    {
                        length = 0u;
                        state.cursor = 0u;
                        state.selectAll = false;
                    }

                    for (usize idx = 0; idx < clip.size();)
                    {
                        const u8 lead = static_cast<u8>(clip[idx]);
                        if (lead == '\r' || lead == '\n')
                        {
                            break;
                        }

                        u32 cpLen = 1u;
                        if ((lead & 0xE0u) == 0xC0u)
                        {
                            cpLen = 2u;
                        }
                        else if ((lead & 0xF0u) == 0xE0u)
                        {
                            cpLen = 3u;
                        }
                        else if ((lead & 0xF8u) == 0xF0u)
                        {
                            cpLen = 4u;
                        }

                        if (idx + cpLen > clip.size() || length + cpLen > capacity)
                        {
                            break;
                        }

                        for (u32 i = length; i > state.cursor; --i)
                        {
                            buffer[i + cpLen - 1u] = buffer[i - 1u];
                        }
                        for (u32 b = 0; b < cpLen; ++b)
                        {
                            buffer[state.cursor + b] = clip[idx + b];
                        }
                        length += cpLen;
                        state.cursor += cpLen;
                        idx += cpLen;
                        changed = true;
                    }
                    state.blinkTimer = 0.f;
                }
            }
            else
            {
                bool undoPushedThisFrame = false;
                auto pushUndoOnce = [&]()
                {
                    if (!undoPushedThisFrame)
                    {
                        pushUndo();
                        undoPushedThisFrame = true;
                    }
                };

                auto deleteAll = [&]()
                {
                    if (length > 0u)
                    {
                        pushUndoOnce();
                        length = 0u;
                        state.cursor = 0u;
                        state.selectAll = false;
                        changed = true;
                    }
                };

                auto insertChar = [&](char c)
                {
                    if (state.selectAll)
                    {
                        deleteAll();
                    }

                    if (length < capacity)
                    {
                        pushUndoOnce();
                        for (u32 i = length; i > state.cursor; --i)
                        {
                            buffer[i] = buffer[i - 1u];
                        }
                        buffer[state.cursor] = c;
                        ++length;
                        ++state.cursor;
                        state.blinkTimer = 0.f;
                        changed = true;
                    }
                };

                auto utf8PrevBoundary = [&](u32 pos) -> u32
                {
                    if (pos == 0u)
                    {
                        return 0u;
                    }
                    --pos;
                    while (pos > 0u && (u8(buffer[pos]) & 0xC0u) == 0x80u)
                    {
                        --pos;
                    }
                    return pos;
                };

                auto utf8NextBoundary = [&](u32 pos) -> u32
                {
                    if (pos >= length)
                    {
                        return length;
                    }
                    ++pos;
                    while (pos < length && (u8(buffer[pos]) & 0xC0u) == 0x80u)
                    {
                        ++pos;
                    }
                    return pos;
                };

                auto isWordChar = [](char c) -> bool
                {
                    const u8 ch = u8(c);
                    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ||
                        ch == '_' || ch >= 0x80u;
                };

                auto wordPrevBoundary = [&](u32 pos) -> u32
                {
                    while (pos > 0u && !isWordChar(buffer[pos - 1u]))
                    {
                        pos = utf8PrevBoundary(pos);
                    }
                    while (pos > 0u && isWordChar(buffer[pos - 1u]))
                    {
                        pos = utf8PrevBoundary(pos);
                    }
                    return pos;
                };

                auto wordNextBoundary = [&](u32 pos) -> u32
                {
                    while (pos < length && isWordChar(buffer[pos]))
                    {
                        pos = utf8NextBoundary(pos);
                    }
                    while (pos < length && !isWordChar(buffer[pos]))
                    {
                        pos = utf8NextBoundary(pos);
                    }
                    return pos;
                };

                if (ctx.key_pressed_this_frame(keyboard_key::left))
                {
                    if (state.selectAll)
                    {
                        state.cursor = 0u;
                        state.selectAll = false;
                    }
                    else if (state.cursor > 0u)
                    {
                        state.cursor = primaryMod ? wordPrevBoundary(state.cursor) : utf8PrevBoundary(state.cursor);
                    }
                    state.blinkTimer = 0.f;
                }

                if (ctx.key_pressed_this_frame(keyboard_key::right))
                {
                    if (state.selectAll)
                    {
                        state.cursor = length;
                        state.selectAll = false;
                    }
                    else if (state.cursor < length)
                    {
                        state.cursor = primaryMod ? wordNextBoundary(state.cursor) : utf8NextBoundary(state.cursor);
                    }
                    state.blinkTimer = 0.f;
                }

                if (ctx.key_pressed_this_frame(keyboard_key::home))
                {
                    state.cursor = 0u;
                    state.selectAll = false;
                    state.blinkTimer = 0.f;
                }

                if (ctx.key_pressed_this_frame(keyboard_key::end))
                {
                    state.cursor = length;
                    state.selectAll = false;
                    state.blinkTimer = 0.f;
                }

                if (ctx.key_pressed_this_frame(keyboard_key::backspace))
                {
                    if (state.selectAll)
                    {
                        deleteAll();
                    }
                    else if (state.cursor > 0u)
                    {
                        pushUndoOnce();
                        const u32 prev = primaryMod ? wordPrevBoundary(state.cursor) : utf8PrevBoundary(state.cursor);
                        const u32 count = state.cursor - prev;
                        for (u32 i = prev; i + count < length; ++i)
                        {
                            buffer[i] = buffer[i + count];
                        }
                        length -= count;
                        state.cursor = prev;
                        changed = true;
                    }
                    state.blinkTimer = 0.f;
                }

                if (ctx.key_pressed_this_frame(keyboard_key::del))
                {
                    if (state.selectAll)
                    {
                        deleteAll();
                    }
                    else if (state.cursor < length)
                    {
                        pushUndoOnce();
                        const u32 next = primaryMod ? wordNextBoundary(state.cursor) : utf8NextBoundary(state.cursor);
                        const u32 count = next - state.cursor;
                        for (u32 i = state.cursor; i + count < length; ++i)
                        {
                            buffer[i] = buffer[i + count];
                        }
                        length -= count;
                        changed = true;
                    }
                    state.blinkTimer = 0.f;
                }

                const span<const u32> codepoints = ctx.text_input_codepoints();
                if (!codepoints.empty())
                {
                    for (const u32 cp : codepoints)
                    {
                        if (cp < 0x20u || cp == 0x7Fu)
                        {
                            continue;
                        }

                        char utf8[4];
                        u32 n = 0;
                        if (cp < 0x80u)
                        {
                            utf8[0] = char(cp);
                            n = 1;
                        }
                        else if (cp < 0x800u)
                        {
                            utf8[0] = char(0xC0u | (cp >> 6));
                            utf8[1] = char(0x80u | (cp & 0x3Fu));
                            n = 2;
                        }
                        else if (cp < 0x10000u)
                        {
                            utf8[0] = char(0xE0u | (cp >> 12));
                            utf8[1] = char(0x80u | ((cp >> 6) & 0x3Fu));
                            utf8[2] = char(0x80u | (cp & 0x3Fu));
                            n = 3;
                        }
                        else if (cp <= 0x10FFFFu)
                        {
                            utf8[0] = char(0xF0u | (cp >> 18));
                            utf8[1] = char(0x80u | ((cp >> 12) & 0x3Fu));
                            utf8[2] = char(0x80u | ((cp >> 6) & 0x3Fu));
                            utf8[3] = char(0x80u | (cp & 0x3Fu));
                            n = 4;
                        }

                        const u32 effectiveLength = state.selectAll ? 0u : length;
                        if (n > 0 && effectiveLength + n <= capacity)
                        {
                            for (u32 b = 0; b < n; ++b)
                            {
                                insertChar(utf8[b]);
                            }
                        }
                    }
                }
                else if (!primaryMod)
                {
                    for (u8 k = static_cast<u8>(keyboard_key::a); k <= static_cast<u8>(keyboard_key::z); ++k)
                    {
                        if (ctx.key_pressed_this_frame(static_cast<keyboard_key>(k)))
                        {
                            const char base = shiftMod ? 'A' : 'a';
                            insertChar(static_cast<char>(base + (k - static_cast<u8>(keyboard_key::a))));
                        }
                    }

                    for (u8 k = static_cast<u8>(keyboard_key::num_0); k <= static_cast<u8>(keyboard_key::num_9); ++k)
                    {
                        if (ctx.key_pressed_this_frame(static_cast<keyboard_key>(k)))
                        {
                            insertChar(static_cast<char>('0' + (k - static_cast<u8>(keyboard_key::num_0))));
                        }
                    }

                    if (ctx.key_pressed_this_frame(keyboard_key::space))
                    {
                        insertChar(' ');
                    }

                    if (ctx.key_pressed_this_frame(keyboard_key::minus))
                    {
                        insertChar(shiftMod ? '_' : '-');
                    }

                    if (ctx.key_pressed_this_frame(keyboard_key::period))
                    {
                        insertChar('.');
                    }
                }
            }
        }

        const font_state font = resolve_font(ctx, style.font, style.fontSize);

        const f32 fullW = length > 0u
            ? measure_text_width(ctx.get_layout(), string_view{buffer, length}, font.font, font.fontSize)
            : 0.f;
        const f32 cursorOffsetX = state.cursor > 0u
            ? measure_text_width(ctx.get_layout(), string_view{buffer, state.cursor}, font.font, font.fontSize)
            : 0.f;

        if (hasBoxRect && boxRect.width > 0.f)
        {
            const f32 innerW = max(boxRect.width - style.padding.left - style.padding.right, 1.f);
            if (!state.focused || fullW <= innerW)
            {
                state.scrollX = 0.f;
            }
            else
            {
                if (cursorOffsetX - state.scrollX > innerW - 2.f)
                {
                    state.scrollX = cursorOffsetX - innerW + 2.f;
                }
                else if (cursorOffsetX - state.scrollX < 0.f)
                {
                    state.scrollX = cursorOffsetX;
                }
                state.scrollX = max(0.f, min(state.scrollX, max(0.f, fullW - innerW + 2.f)));
            }
        }
        else
        {
            state.scrollX = 0.f;
        }

        {
            // NOTE: keep the returned scope alive until the end of this block; the container
            // (and thus the text added below) is only closed when it is destroyed.
            const container_descriptor boxDesc{
                .elementId = id,
                .direction = layout_direction::left_to_right,
                .width = style.width,
                .height = style.height,
                .backgroundColor = state.focused ? style.focusedBackgroundColor : style.backgroundColor,
                .cornerRadius = vec4::splat(style.cornerRadius),
                .borderColor = state.focused ? style.focusedBorderColor : style.borderColor,
                .borderWidth = style.borderWidth,
                .padding = style.padding,
                .alignment =
                    (style.centerText && state.scrollX == 0.f) ? alignment::center() : alignment::center_left(),
                .scrollOffset = {state.scrollX, 0.f},
                .clipChildren = true,
            };

            ui::begin_container(ctx.get_layout(), boxDesc);

            const bool isEmpty = (length == 0u);
            const hashed_string_view displayText =
                isEmpty ? placeholder : hashed_string_view{string_view{buffer, length}};

            add_text(ctx.get_layout(),
                {
                    .text = displayText,
                    .color = isEmpty ? style.placeholderColor : style.textColor,
                    .font = font.font,
                    .fontSize = font.fontSize,
                });

            ui::end_container(ctx.get_layout());
        }

        if (state.focused && hasBoxRect && boxRect.width > 0.f && boxRect.height > 0.f)
        {
            f32 textStartX = boxRect.x + style.padding.left - state.scrollX;

            if (style.centerText && state.scrollX == 0.f)
            {
                const string_view displaySV = length > 0u ? string_view{buffer, length} : placeholder;
                const f32 textW = measure_text_width(ctx.get_layout(), displaySV, font.font, font.fontSize);
                const f32 innerW = boxRect.width - style.padding.left - style.padding.right;
                textStartX += max(0.f, (innerW - textW) * 0.5f);
            }

            const f32 topY = boxRect.y + style.padding.top;
            const f32 botY = boxRect.y + boxRect.height - style.padding.bottom;

            if (state.selectAll && length > 0u)
            {
                const f32 maxW = boxRect.width - style.padding.left - style.padding.right;
                const f32 selW = fullW < maxW ? fullW : maxW;

                if (selW > 0.f)
                {
                    draw_command selCmd{};
                    selCmd.kind = draw_command_kind::rect;
                    selCmd.fill = style.selectionColor;
                    selCmd.rect.bounds = rect{textStartX, topY, selW, botY - topY};
                    ctx.add_draw_command(selCmd, &boxRect);
                }
            }
            else if (state.blinkTimer < 0.53f)
            {
                const f32 caretX = textStartX + cursorOffsetX + 0.5f;
                ctx.draw_line({caretX, topY}, {caretX, botY}, style.caretColor, 1.5f, &boxRect);
            }
        }

        return text_input_result{
            .changed = changed,
            .submitted = submitted,
            .cancelled = cancelled,
        };
    }

    bool filter_input(context& ctx,
        layout_id id,
        char* buffer,
        u32& length,
        u32 capacity,
        hashed_string_view placeholder,
        const text_input_style& style)
    {
        text_input_style s = style;
        if (s.padding.right < 22.f)
        {
            s.padding.right = 22.f;
        }

        const bool wasFocused = ctx.is_text_input_focused(id);
        bool changed = bool(text_input(ctx, id, buffer, length, capacity, placeholder, s));

        if (wasFocused && ctx.key_pressed_this_frame(keyboard_key::escape) && length > 0)
        {
            length = 0;
            if (capacity > 0)
            {
                buffer[0] = '\0';
            }
            ctx.focus_text_input(id);
            changed = true;
        }

        if (length > 0)
        {
            const id_scope clearScope{ctx, id.value};
            const layout_id clearBtnId = ctx.make_id("clear");
            const bool hovered = ctx.is_hovered(clearBtnId);
            const theme& t = ctx.get_theme();
            constexpr f32 btnSize = 15.f;

            {
                auto clearBtn = container_builder{}
                                    .id(clearBtnId)
                                    .width(fixed_size(btnSize))
                                    .height(fixed_size(btnSize))
                                    .background_color(hovered ? color{1.f, 1.f, 1.f, 0.12f} : color{})
                                    .corner_radius(3.f)
                                    .align(alignment::center())
                                    .floating({
                                        .anchorId = id,
                                        .anchorPoint = alignment::center_right(),
                                        .selfPoint = alignment::center_right(),
                                        .offset = {-4.f, 0.f},
                                    })
                                    .build(ctx.get_layout());

                add_icon(ctx.get_layout(),
                    {
                        .icon = ctx.get_builtin_icons().cross,
                        .color = hovered ? t.text : t.textDisabled,
                        .size = btnSize,
                        .halfSize = 3.5f,
                        .thickness = 1.4f,
                    });
            }

            if (ctx.was_clicked(clearBtnId))
            {
                length = 0;
                if (capacity > 0)
                {
                    buffer[0] = '\0';
                }
                ctx.focus_text_input(id);
                changed = true;
            }
        }

        return changed;
    }

    list_clipper::list_clipper(context& ctx, layout_id scrollId, u32 itemCount, f32 itemHeight, f32 gap) :
        m_ctx{&ctx}, m_itemCount{itemCount}, m_stride{max(itemHeight + gap, 1.f)}, m_gap{gap}
    {
        rect scrollRect{};
        ctx.get_last_frame_rect(scrollId, scrollRect);
        const vec2 scrollOffset = ctx.get_scroll_offset(scrollId);
        const f32 viewH = scrollRect.height > 0.f ? scrollRect.height : 400.f;

        m_displayStart = min(itemCount, u32(max(0.f, std::floor(scrollOffset.y / m_stride))));
        const u32 visibleCount = u32(std::ceil(viewH / m_stride)) + 2u;
        m_displayEnd = min(itemCount, m_displayStart + visibleCount);

        if (m_displayStart > 0)
        {
            const f32 topH = max(0.f, f32(m_displayStart) * m_stride - m_gap);
            auto topSpacer =
                container_builder{}.width(percent_size(1.f)).height(fixed_size(topH)).build(ctx.get_layout());
        }
    }

    list_clipper::~list_clipper()
    {
        if (m_ctx && m_displayEnd < m_itemCount)
        {
            const f32 bottomH = max(0.f, f32(m_itemCount - m_displayEnd) * m_stride - m_gap);
            auto bottomSpacer =
                container_builder{}.width(percent_size(1.f)).height(fixed_size(bottomH)).build(m_ctx->get_layout());
        }
    }

    void scroll_to_item(context& ctx, layout_id scrollId, u32 itemIndex, f32 itemHeight, f32 gap)
    {
        rect scrollRect{};
        if (!ctx.get_last_frame_rect(scrollId, scrollRect) || scrollRect.height <= 0.f)
        {
            return;
        }

        const f32 stride = max(itemHeight + gap, 1.f);
        const f32 rowTop = f32(itemIndex) * stride;
        const f32 rowBottom = rowTop + itemHeight;
        vec2 offset = ctx.get_scroll_offset(scrollId);

        if (rowTop < offset.y)
        {
            offset.y = rowTop;
            ctx.set_scroll_offset(scrollId, offset);
        }
        else if (rowBottom > offset.y + scrollRect.height)
        {
            offset.y = max(0.f, rowBottom - scrollRect.height);
            ctx.set_scroll_offset(scrollId, offset);
        }
    }

    bool scroll_to_id(context& ctx, layout_id scrollId, layout_id itemId)
    {
        rect scrollRect{};
        rect itemRect{};

        if (!ctx.get_last_frame_rect(scrollId, scrollRect) || scrollRect.height <= 0.f ||
            !ctx.get_last_frame_rect(itemId, itemRect))
        {
            return false;
        }

        vec2 offset = ctx.get_scroll_offset(scrollId);
        const f32 itemTop = itemRect.y - scrollRect.y + offset.y;
        const f32 itemBottom = itemTop + itemRect.height;

        if (itemTop < offset.y)
        {
            offset.y = max(0.f, itemTop);
            ctx.set_scroll_offset(scrollId, offset);
        }
        else if (itemBottom > offset.y + scrollRect.height)
        {
            offset.y = max(0.f, itemBottom - scrollRect.height);
            ctx.set_scroll_offset(scrollId, offset);
        }

        return true;
    }
}
