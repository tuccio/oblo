#pragma once

#include <oblo/core/dynamic_array.hpp>
#include <oblo/core/flat_hash_map.hpp>
#include <oblo/core/handle_flat_pool_map.hpp>
#include <oblo/core/span.hpp>
#include <oblo/core/string/hashed_string_view.hpp>
#include <oblo/core/string/string_view.hpp>
#include <oblo/core/time/time.hpp>
#include <oblo/core/unique_ptr.hpp>
#include <oblo/input/input_event.hpp>
#include <oblo/math/vec2.hpp>
#include <oblo/math/vec4.hpp>
#include <oblo/ui/forward.hpp>
#include <oblo/ui/layout.hpp>
#include <oblo/ui/texture.hpp>

namespace oblo::ui
{
    struct font;
    using font_id = h16<font>;

    struct viewport;
    using viewport_id = h32<viewport>;

    enum class cursor_shape : u8
    {
        arrow,
        ibeam,
        hand,
        resize_ew,
        resize_ns,
        resize_nesw,
        resize_nwse,
        move,
    };

    struct clipboard_callbacks
    {
        string_view (*get)(void* user){};
        void (*set)(void* user, string_view text){};
        void* user{};
    };

    struct draw_intent
    {
        layout_id id;
        rect local;
        color fill;
        vec4 cornerRadius;
        string_view text;
        color textColor;
        f32 fontHeight;
        bool hasText;
    };

    enum class draw_command_kind : u8
    {
        rect,
        textured_rect,
        line,
        cubic_bezier,
        triangle,
        gradient_rect_h,
        gradient_rect_v,
        clip,
    };

    struct draw_rect_data
    {
        rect bounds;
        vec4 cornerRadius;
        color borderColor;
        f32 borderWidth;
    };

    struct draw_textured_rect_data
    {
        rect bounds;
        vec4 uvRect;
        h32<texture> texture;
    };

    struct draw_line_data
    {
        vec2 p0;
        vec2 p1;
        f32 thickness;
    };

    struct draw_cubic_bezier_data
    {
        vec2 p0;
        vec2 p1;
        vec2 p2;
        vec2 p3;
        f32 thickness;
    };

    struct draw_triangle_data
    {
        vec2 p0;
        vec2 p1;
        vec2 p2;
    };

    struct draw_clip_data
    {
        rect bounds;
        bool enabled;
    };

    struct draw_command
    {
        color fill;

        union {
            draw_rect_data rect;
            draw_textured_rect_data texturedRect;
            draw_line_data line;
            draw_cubic_bezier_data cubicBezier;
            draw_triangle_data triangle;
            draw_clip_data clip;
        };

        draw_command_kind kind{draw_command_kind::rect};
    };

    static_assert(std::is_trivially_copyable_v<draw_command>);
    static_assert(sizeof(draw_command) <= 72);

    struct theme
    {
        color text{0.91f, 0.92f, 0.94f, 1.f};
        color textDisabled{0.52f, 0.55f, 0.61f, 1.f};
        color windowBg{0.075f, 0.080f, 0.092f, 1.f};
        color panelBg{0.098f, 0.104f, 0.118f, 1.f};
        color rowAltBg{0.086f, 0.091f, 0.104f, 1.f};
        color popupBg{0.110f, 0.116f, 0.132f, 1.f};
        color border{0.155f, 0.165f, 0.190f, 1.f};
        color accent{0.36f, 0.60f, 0.92f, 1.f};
        color frameBg{0.125f, 0.132f, 0.150f, 1.f};
        color frameBgHovered{0.160f, 0.170f, 0.194f, 1.f};
        color frameBgActive{0.195f, 0.210f, 0.240f, 1.f};
        color scrollbarTrack{0.0f, 0.0f, 0.0f, 0.0f};
        color scrollbarThumb{0.24f, 0.26f, 0.31f, 0.55f};
        color scrollbarThumbHovered{0.36f, 0.39f, 0.46f, 0.85f};
        color hoverOverlay{1.f, 1.f, 1.f, 0.05f};
        color subtleOverlay{1.f, 1.f, 1.f, 0.02f};
        f32 selectionAlpha{0.18f};
        f32 cornerRadius{6.f};
        f32 borderWidth{1.f};
        f32 scrollbarWidth{6.f};
        f32 doubleClickSeconds{0.35f};
        u16 fontSize{14};
    };

    struct panel_style
    {
        color backgroundColor{0.15f, 0.15f, 0.18f, 1.f};
        f32 cornerRadius{6.f};
        padding padding{8.f, 8.f, 8.f, 8.f};
        layout_direction direction{layout_direction::top_to_bottom};
        f32 gap{4.f};

        sizing width{fit_size()};
        sizing height{fit_size()};

        alignment alignment{alignment::top_left()};

        // Optional animation/enter/exit animation for this panel.
        animation_config animation{};
    };

    struct button_style
    {
        color idleColor{0.25f, 0.25f, 0.30f, 1.f};
        color hoverColor{0.35f, 0.35f, 0.42f, 1.f};
        color activeColor{0.45f, 0.45f, 0.55f, 1.f};
        color textColor{1.f, 1.f, 1.f, 1.f};
        f32 cornerRadius{4.f};
        padding padding{10.f, 10.f, 6.f, 6.f};

        sizing width{fit_size()};
        sizing height{fit_size()};

        font_id font{};
        u16 fontSize{};
    };

    struct label_style
    {
        color textColor{1.f, 1.f, 1.f, 1.f};
        color backgroundColor{0.f, 0.f, 0.f, 0.f};
        padding padding{2.f, 2.f, 2.f, 2.f};

        sizing width{fit_size()};
        sizing height{fit_size()};

        font_id font{};
        u16 fontSize{};

        // Truncates the text with "..." to fit the width the label had last frame.
        // Requires a non-empty id and a non-fit width (e.g. percent_size) to be meaningful.
        bool ellipsis{};
    };

    struct checkbox_style
    {
        color boxColor{0.25f, 0.25f, 0.30f, 1.f};
        color checkColor{1.f, 1.f, 1.f, 1.f};
        color textColor{1.f, 1.f, 1.f, 1.f};
        f32 cornerRadius{4.f};
        f32 boxSize{18.f};
        f32 gap{8.f};
        padding padding{4.f, 4.f, 4.f, 4.f};

        font_id font{};
        u16 fontSize{};
    };

    struct slider_style
    {
        color trackColor{0.20f, 0.20f, 0.25f, 1.f};
        color fillColor{0.40f, 0.50f, 0.90f, 1.f};
        color handleColor{1.f, 1.f, 1.f, 1.f};
        f32 cornerRadius{10.f};
        f32 handleSize{16.f};
        f32 trackHeight{22.f};
        padding padding{4.f, 4.f, 4.f, 4.f};

        sizing width{fixed_size(200.f)};
        sizing height{fit_size()};
    };

    struct radio_style
    {
        color boxColor{0.25f, 0.25f, 0.30f, 1.f};
        color checkColor{0.40f, 0.50f, 0.90f, 1.f};
        color textColor{1.f, 1.f, 1.f, 1.f};
        f32 boxSize{18.f};
        f32 gap{8.f};
        padding padding{4.f, 4.f, 4.f, 4.f};

        font_id font{};
        u16 fontSize{};
    };

    struct combo_style
    {
        color idleColor{0.25f, 0.25f, 0.30f, 1.f};
        color hoverColor{0.35f, 0.35f, 0.42f, 1.f};
        color activeColor{0.45f, 0.45f, 0.55f, 1.f};
        color textColor{1.f, 1.f, 1.f, 1.f};
        color popupColor{0.18f, 0.18f, 0.22f, 1.f};
        color popupHoverColor{0.30f, 0.30f, 0.38f, 1.f};
        color popupTextColor{1.f, 1.f, 1.f, 1.f};
        f32 cornerRadius{4.f};
        f32 itemGap{2.f};
        f32 popupPadding{4.f};
        padding padding{10.f, 10.f, 6.f, 6.f};

        sizing width{fit_size()};
        sizing height{fit_size()};

        font_id font{};
        u16 fontSize{};
    };

    struct font_state
    {
        font_id font;
        u16 fontSize;
    };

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

    class context
    {
    public:
        context();
        context(const context&) = delete;
        context(context&&) noexcept = delete;
        ~context();

        context& operator=(const context&) = delete;
        context& operator=(context&&) noexcept = delete;

        bool init();
        void shutdown();

        void begin_frame(span<const input_event> events, time dt, vec2 layoutSize, f32 dpiScale = 1.f);
        void end_frame();

        viewport_id create_viewport();
        void destroy_viewport(viewport_id vp);
        void begin_viewport_frame(
            viewport_id vp, span<const input_event> events, time dt, vec2 layoutSize, f32 dpiScale = 1.f);
        void end_viewport_frame(viewport_id vp);
        void set_active_viewport(viewport_id vp);
        viewport_id active_viewport() const;

        f32 dpi_scale() const
        {
            return m_vp->dpiScale;
        }

        f32 dpi_scale(viewport_id vp) const;

        void push_id(string_view str);
        void push_id(u32 id);
        void push_id(u64 id);
        void pop_id();

        layout_id make_id(string_view str) const;
        layout_id make_id(u32 id) const;
        layout_id make_id(u64 id) const;

        class id_scope
        {
        public:
            id_scope(context& ctx, string_view str) : m_ctx{&ctx}
            {
                m_ctx->push_id(str);
            }

            id_scope(context& ctx, u32 id) : m_ctx{&ctx}
            {
                m_ctx->push_id(id);
            }

            id_scope(context& ctx, u64 id) : m_ctx{&ctx}
            {
                m_ctx->push_id(id);
            }

            id_scope(const id_scope&) = delete;
            id_scope(id_scope&&) noexcept = delete;
            id_scope& operator=(const id_scope&) = delete;
            id_scope& operator=(id_scope&&) noexcept = delete;

            ~id_scope()
            {
                m_ctx->pop_id();
            }

        private:
            context* m_ctx;
        };

        OBLO_FORCEINLINE layout_state& get_layout()
        {
            return *m_vp->layout;
        }

        bool is_active(layout_id id) const;
        bool is_hovered(layout_id id) const;
        bool was_clicked(layout_id id) const;
        bool was_double_clicked(layout_id id) const;

        struct drag_edit_state
        {
            layout_id id{};
            char buffer[64]{};
            u32 length{};
        };

        drag_edit_state& drag_edit()
        {
            return m_dragEdit;
        }

        text_input_state& text_input_state_for(layout_id id)
        {
            return m_textInputs[id];
        }

        void focus_text_input(layout_id id, bool selectAll = false)
        {
            for (auto& [otherId, st] : m_textInputs)
            {
                if (otherId != id)
                {
                    st.focused = false;
                    st.selectAll = false;
                }
            }
            auto& st = m_textInputs[id];
            st.focused = true;
            st.selectAll = selectAll;
            st.cursor = ~u32{};
            st.blinkTimer = 0.f;
        }

        bool is_text_input_focused(layout_id id) const
        {
            const auto it = m_textInputs.find(id);
            return it != m_textInputs.end() && it->second.focused;
        }

        bool tooltip_ready(layout_id targetId, f32 delay = 0.4f);

        bool get_last_frame_rect(layout_id id, rect& out) const;

        bool is_any_popup_open() const
        {
            return !m_openPopups.empty();
        }

        bool is_popup_open(layout_id id) const
        {
            const auto it = m_openPopups.find(id);
            if (it != m_openPopups.end() && it->second)
            {
                return true;
            }
            return ui::is_popup_open(*m_vp->layout, id);
        }

        void set_popup_open(layout_id id, bool state)
        {
            if (state)
            {
                m_openPopups[id] = true;
            }
            else
            {
                m_openPopups.erase(id);
            }
            ui::set_popup_open(*m_vp->layout, id, state);
        }

        void mark_popup_opened(layout_id id)
        {
            m_vp->popupOpenedThisFrame[id] = true;
        }

        bool popup_opened_this_frame(layout_id id) const
        {
            return m_vp->popupOpenedThisFrame.contains(id);
        }

        void set_submenu_owner(layout_id popupId, layout_id ownerId)
        {
            m_vp->submenuOwners[popupId] = ownerId;
        }

        void push_popup(layout_id id)
        {
            m_vp->popupStack.push_back(id);
        }

        void pop_popup()
        {
            OBLO_ASSERT(!m_vp->popupStack.empty());
            m_vp->popupStack.pop_back();
        }

        layout_id current_popup() const
        {
            return m_vp->popupStack.empty() ? layout_id{} : m_vp->popupStack.back();
        }

        bool is_inside_submenu(layout_id ownerId, vec2 p) const
        {
            for (const auto& [popupId, owner] : m_vp->prevSubmenuOwners)
            {
                if (owner == ownerId)
                {
                    rect r{};

                    if (get_last_frame_rect(popupId, r) && r.contains(p))
                    {
                        return true;
                    }
                }
            }

            return false;
        }

        void add_fallback_font(font_id primary, font_id fallback)
        {
            ui::add_fallback_font(*m_mainViewport.layout, primary, fallback);
        }

        span<const texture_command> get_texture_commands() const;

        // Atlas textures generated from rendered glyphs, with their CPU-side pixel data.
        // Valid for as long as the context is alive.
        span<const texture> get_textures() const;

        h32<texture> create_rgba_texture(u32 width, u32 height, span<const byte> rgbaPixels);

        // Draw commands generated from the layout at end_frame, in paint order.
        span<const draw_command> get_draw_commands() const;
        span<const draw_command> get_draw_commands(viewport_id vp) const;

        const vec2& mouse_position() const
        {
            return m_vp->mousePosition;
        }

        const vec2& mouse_delta() const
        {
            return m_vp->mouseDelta;
        }

        const vec2& mouse_wheel() const
        {
            return m_vp->mouseWheel;
        }

        layout_id hovered_id() const
        {
            return m_vp->hoveredId;
        }

        layout_id active_id() const
        {
            return m_vp->activeId;
        }

        layout_id pressed_id() const
        {
            return m_vp->pressedId;
        }

        layout_id right_pressed_id() const
        {
            return m_vp->rightPressedId;
        }

        void consume_mouse_wheel()
        {
            m_vp->mouseWheel = {};
        }

        bool is_hovered_or_descendant(layout_id id) const
        {
            return m_vp->layout && ui::is_ancestor_or_self(*m_vp->layout, id, m_vp->hoveredId);
        }

        bool is_current_container_hovered() const
        {
            return m_vp->layout && is_hovered_or_descendant(ui::get_current_container_id(*m_vp->layout));
        }

        bool was_clicked_in(layout_id containerId, mouse_key key = mouse_key::left) const
        {
            if (!m_vp->layout || !mouse_released_this_frame(key))
            {
                return false;
            }
            const layout_id pressId = m_vp->releasedActiveId[u32(key)];
            return ui::is_ancestor_or_self(*m_vp->layout, containerId, pressId) &&
                ui::is_ancestor_or_self(*m_vp->layout, containerId, m_vp->hoveredId);
        }

        bool was_clicked_in_current_container(mouse_key key = mouse_key::left) const
        {
            return m_vp->layout && was_clicked_in(ui::get_current_container_id(*m_vp->layout), key);
        }

        bool key_down(keyboard_key key) const
        {
            return m_vp->keysDown.contains(key);
        }

        bool primary_mod_down() const
        {
#ifdef __APPLE__
            return key_down(keyboard_key::left_super) || key_down(keyboard_key::right_super);
#else
            return key_down(keyboard_key::left_ctrl) || key_down(keyboard_key::right_ctrl);
#endif
        }

        bool key_pressed_this_frame(keyboard_key key) const
        {
            return m_vp->keysPressedThisFrame.contains(key);
        }

        void add_draw_command(const draw_command& cmd, const rect* clip = nullptr);
        void add_layer_draw_command(const draw_command& cmd, z_order order, const rect* clip = nullptr);
        void add_layer_draw_command(const draw_command& cmd, draw_layer layer, const rect* clip = nullptr);

        void draw_line(vec2 p0, vec2 p1, color c, f32 thickness = 1.f, const rect* clip = nullptr);

        void draw_cubic_bezier(
            vec2 p0, vec2 p1, vec2 p2, vec2 p3, color c, f32 thickness = 2.f, const rect* clip = nullptr);

        void draw_triangle(vec2 p0, vec2 p1, vec2 p2, color c, const rect* clip = nullptr);

        void draw_text(
            vec2 pos, string_view text, color c, font_id font = {}, u16 fontSize = 0, const rect* clip = nullptr);

        bool mouse_clicked_this_frame(mouse_key key) const
        {
            return m_vp->clickedThisFrame.contains(key);
        }

        const vec2& mouse_click_position(mouse_key key) const
        {
            return m_vp->mouseClickPosition[u32(key)];
        }

        bool mouse_released_this_frame(mouse_key key) const
        {
            return m_vp->releasedThisFrame.contains(key);
        }

        bool mouse_down_this_frame(mouse_key key) const
        {
            return m_vp->mouseDown.contains(key);
        }

        void push_font(font_id font, u16 fontSize)
        {
            m_fontStack.emplace_back(font, fontSize);
        }

        void pop_font()
        {
            m_fontStack.pop_back();
        }

        font_state get_current_font() const
        {
            return m_fontStack.empty() ? font_state{} : m_fontStack.back();
        }

        layout_id& color_picker_id()
        {
            return m_colorPickerId;
        }

        f32& color_picker_hue()
        {
            return m_colorPickerHue;
        }

        f32 dt_seconds() const
        {
            return m_vp->dtSeconds;
        }

        span<const u32> text_input_codepoints() const
        {
            return m_vp->textInputCodepoints;
        }

        void set_cursor(cursor_shape cursor)
        {
            m_vp->requestedCursor = cursor;
        }

        cursor_shape requested_cursor() const
        {
            return m_vp->requestedCursor;
        }

        cursor_shape requested_cursor(viewport_id vp) const;

        void set_clipboard_callbacks(const clipboard_callbacks& cb)
        {
            m_clipboard = cb;
        }

        string_view get_clipboard_text() const
        {
            return m_clipboard.get ? m_clipboard.get(m_clipboard.user) : string_view{};
        }

        void set_clipboard_text(string_view text) const
        {
            if (m_clipboard.set)
            {
                m_clipboard.set(m_clipboard.user, text);
            }
        }

        bool want_capture_mouse() const
        {
            return bool(m_vp->hoveredId) || bool(m_vp->activeId);
        }

        bool want_capture_keyboard() const
        {
            return m_vp->wantCaptureKeyboard;
        }

        void set_want_capture_keyboard(bool capture)
        {
            m_vp->wantCaptureKeyboard = capture;
        }

        const theme& get_theme() const
        {
            return m_theme;
        }

        void set_theme(const theme& t)
        {
            m_theme = t;
        }

        bool is_dragging() const
        {
            return m_dragDrop.active;
        }

        hashed_string_view drag_drop_type() const
        {
            return m_dragDrop.active ? m_dragDrop.type : hashed_string_view{};
        }

        bool begin_drag_drop_source(layout_id sourceId);
        void set_drag_drop_payload(hashed_string_view type, span<const byte> data);
        bool begin_drag_drop_target(layout_id targetId);
        span<const byte> accept_drag_drop_payload(hashed_string_view type);

        vec2 get_scroll_offset(layout_id id) const;
        void set_scroll_offset(layout_id id, vec2 offset);

        bool is_disabled() const
        {
            return m_vp->disabledDepth > 0;
        }

        void begin_disabled(bool disabled = true)
        {
            if (disabled)
            {
                ++m_vp->disabledDepth;
            }
        }

        void end_disabled(bool disabled = true)
        {
            if (disabled && m_vp->disabledDepth > 0)
            {
                --m_vp->disabledDepth;
            }
        }

        bool is_tree_open(layout_id id) const;
        bool is_tree_open_or_init(layout_id id, bool defaultOpen);
        void set_tree_open(layout_id id, bool open);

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

        dynamic_array<table_state>& table_stack()
        {
            return m_vp->tableStack;
        }

    private:
        struct texture_storage_impl;

        struct layered_draw_command
        {
            draw_command cmd;
            rect clipRect;
            z_order zOrder;
            u32 order{};
            bool hasClipRect;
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
            flags<keyboard_key> keysDown{};
            flags<keyboard_key> keysPressedThisFrame{};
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

        void begin_viewport_frame_impl(viewport_state& vp,
            span<const input_event> events,
            time dt,
            vec2 layoutSize,
            f32 dpiScale,
            bool clearTextureCommands);
        void end_viewport_frame_impl(viewport_state& vp, bool flushDragDrop);

        viewport_state* find_viewport(viewport_id vp);
        const viewport_state* find_viewport(viewport_id vp) const;

    private:
        viewport_state m_mainViewport{};
        viewport_state* m_vp{&m_mainViewport};
        viewport_id m_activeViewportId{};
        h32_flat_pool_dense_map<viewport, unique_ptr<viewport_state>> m_viewports;
        unique_ptr<texture_storage_impl> m_textureStorage;
        layout_id m_colorPickerId{};
        f32 m_colorPickerHue{};
        drag_edit_state m_dragEdit{};
        dynamic_array<font_state> m_fontStack;
        flat_hash_map<layout_id, vec2> m_scrollOffsets;
        flat_hash_map<layout_id, bool> m_openPopups;
        flat_hash_map<layout_id, bool> m_openTrees;
        flat_hash_map<layout_id, text_input_state> m_textInputs;
        drag_drop_state m_dragDrop{};
        theme m_theme{};
        clipboard_callbacks m_clipboard{};
    };

    class [[nodiscard]] panel_scope
    {
    public:
        panel_scope() = default;

        panel_scope(const panel_scope&) = delete;
        panel_scope& operator=(const panel_scope&) = delete;
        panel_scope& operator=(panel_scope&&) = delete;

        panel_scope(panel_scope&& o) noexcept : m_ctx{o.m_ctx}
        {
            o.m_ctx = nullptr;
        }

        explicit panel_scope(context& ctx) noexcept : m_ctx{&ctx} {}

        ~panel_scope();

    private:
        context* m_ctx{};
    };

    panel_scope panel(context& ctx, layout_id id, const panel_style& style = {});

    struct scroll_area_style
    {
        color backgroundColor{0.09f, 0.10f, 0.12f, 1.f};
        color borderColor{0.18f, 0.20f, 0.25f, 1.f};
        f32 borderWidth{1.f};
        f32 cornerRadius{4.f};
        padding padding{6.f, 16.f, 6.f, 6.f};
        layout_direction direction{layout_direction::top_to_bottom};
        f32 gap{4.f};
        sizing width{percent_size(1.f)};
        sizing height{fixed_size(200.f)};
        f32 scrollSpeed{32.f};
    };

    panel_scope scroll_area(context& ctx, layout_id id, const scroll_area_style& style = {});

    void open_popup(context& ctx, layout_id id);
    void close_popup(context& ctx, layout_id id);
    bool begin_popup(context& ctx, layout_id id, vec2 position = {}, bool modal = false);
    bool begin_popup_anchored(context& ctx,
        layout_id id,
        layout_id anchorId,
        alignment anchorPoint = alignment::bottom_left(),
        alignment selfPoint = alignment::top_left(),
        vec2 offset = {0.f, 2.f});
    void end_popup(context& ctx);

    bool begin_menu_bar(context& ctx, layout_id id);
    void end_menu_bar(context& ctx);

    enum class menu_placement : u8
    {
        below,
        right,
    };

    bool begin_menu(
        context& ctx, layout_id id, hashed_string_view label, menu_placement placement = menu_placement::below);
    void end_menu(context& ctx);
    bool menu_item(
        context& ctx, layout_id id, hashed_string_view label, hashed_string_view shortcut = {}, bool checked = false);

    struct tree_node_flags
    {
        bool leaf{};
        bool selected{};
        bool defaultOpen{};
        bool noTreePush{};
        u16 indentDepth{};
        f32 fixedHeight{};
    };

    bool tree_node(context& ctx, layout_id id, hashed_string_view label, const tree_node_flags& flags = {});
    void tree_pop(context& ctx);
    bool collapsing_header(context& ctx, layout_id id, hashed_string_view label, bool defaultOpen = false);
    bool selectable(context& ctx, layout_id id, hashed_string_view label, bool selected = false);
    void separator(context& ctx, f32 thickness = 1.f);
    void draw_chevron(
        context& ctx, vec2 center, f32 halfSize, bool down, color c, f32 thickness = 1.5f, const rect* clip = nullptr);
    void tooltip(context& ctx, layout_id targetId, hashed_string_view text);

    bool drag_float(context& ctx,
        layout_id id,
        f32& value,
        f32 speed = 0.1f,
        f32 minVal = 0.f,
        f32 maxVal = 0.f,
        sizing width = fixed_size(72.f),
        color accent = {});

    bool drag_int(context& ctx,
        layout_id id,
        i64& value,
        f32 speed = 1.f,
        i64 minVal = 0,
        i64 maxVal = 0,
        sizing width = fixed_size(72.f));

    bool color_edit3(context& ctx, layout_id id, f32 rgb[3]);

    bool begin_table(context& ctx, layout_id id, u32 columnCount);
    void table_setup_column(
        context& ctx, u32 colIndex, hashed_string_view label, f32 widthWeight = 1.f, f32 fixedWidth = 0.f);
    void table_headers_row(context& ctx);
    void table_next_row(context& ctx);
    void table_set_column_index(context& ctx, u32 colIndex);
    void end_table(context& ctx);

    bool button(context& ctx, layout_id id, hashed_string_view text, const button_style& style = {});

    void label(context& ctx, layout_id id, hashed_string_view text, const label_style& style = {});

    void rich_label(context& ctx, layout_id id, span<const text_span> spans, const label_style& style = {});

    bool checkbox(context& ctx, layout_id id, bool& checked, hashed_string_view text, const checkbox_style& style = {});

    bool radio_button(
        context& ctx, layout_id id, bool& selected, hashed_string_view text, const radio_style& style = {});

    // Builds a radio group by adding options one at a time, each with its own explicit layout id.
    // The group's selection is tracked by the chosen option's id (an empty id means none selected).
    class radio_group_builder
    {
    public:
        radio_group_builder(context& ctx, layout_id& selected, const radio_style& style = {});

        radio_group_builder(const radio_group_builder&) = delete;
        radio_group_builder& operator=(const radio_group_builder&) = delete;
        radio_group_builder(radio_group_builder&&) noexcept = default;
        radio_group_builder& operator=(radio_group_builder&&) noexcept = default;

        ~radio_group_builder() = default;

        // Adds an option with the given id. Returns true if this option was just selected.
        bool add_option(layout_id optionId, hashed_string_view text);

    private:
        context* m_ctx{};
        layout_id* m_selected{};
        radio_style m_style{};
    };

    class combo_box_builder
    {
    public:
        combo_box_builder(context& ctx, layout_id id, hashed_string_view headerText, const combo_style& style = {});

        combo_box_builder(const combo_box_builder&) = delete;
        combo_box_builder(combo_box_builder&&) noexcept = delete;

        combo_box_builder& operator=(const combo_box_builder&) = delete;
        combo_box_builder& operator=(combo_box_builder&&) noexcept = delete;

        ~combo_box_builder();

        bool add_item(layout_id itemId, hashed_string_view text);

    private:
        context* m_ctx{};
        layout_id m_id{};
        combo_style m_style{};
        bool m_open{};
        bool m_popupOpen{};
        bool m_anyItemClicked{};
    };

    bool slider(context& ctx, layout_id id, f32& value, const slider_style& style = {}, f32 min = 0.f, f32 max = 1.f);

    struct text_input_style
    {
        color backgroundColor{0.10f, 0.11f, 0.14f, 1.f};
        color focusedBackgroundColor{0.12f, 0.14f, 0.18f, 1.f};
        color borderColor{0.24f, 0.27f, 0.34f, 1.f};
        color focusedBorderColor{0.34f, 0.64f, 0.94f, 1.f};
        color textColor{0.93f, 0.94f, 0.96f, 1.f};
        color placeholderColor{0.55f, 0.58f, 0.65f, 1.f};
        color selectionColor{0.24f, 0.48f, 0.80f, 0.45f};
        color caretColor{0.93f, 0.94f, 0.96f, 1.f};
        f32 cornerRadius{6.f};
        f32 borderWidth{1.f};
        padding padding{6.f, 6.f, 4.f, 4.f};
        sizing width{percent_size(1.f)};
        sizing height{fit_size()};
        font_id font{};
        u16 fontSize{0};
        bool centerText{false};
    };

    bool text_input(context& ctx,
        layout_id id,
        char* buffer,
        u32& length,
        u32 capacity,
        hashed_string_view placeholder = {},
        const text_input_style& style = {});

    bool filter_input(context& ctx,
        layout_id id,
        char* buffer,
        u32& length,
        u32 capacity,
        hashed_string_view placeholder = "Filter..."_hsv,
        const text_input_style& style = {});

    class list_clipper
    {
    public:
        list_clipper(context& ctx, layout_id scrollId, u32 itemCount, f32 itemHeight, f32 gap = 0.f);
        list_clipper(const list_clipper&) = delete;
        list_clipper& operator=(const list_clipper&) = delete;
        ~list_clipper();

        u32 display_start() const noexcept
        {
            return m_displayStart;
        }

        u32 display_end() const noexcept
        {
            return m_displayEnd;
        }

    private:
        context* m_ctx{};
        u32 m_displayStart{0};
        u32 m_displayEnd{0};
        u32 m_itemCount{0};
        f32 m_stride{0.f};
        f32 m_gap{0.f};
    };

    void scroll_to_item(context& ctx, layout_id scrollId, u32 itemIndex, f32 itemHeight, f32 gap = 0.f);
}
