#pragma once

#include <oblo/core/flags.hpp>
#include <oblo/core/handle.hpp>
#include <oblo/core/invoke/function_ref.hpp>
#include <oblo/core/span.hpp>
#include <oblo/core/string/cstring_view.hpp>
#include <oblo/core/string/string_view.hpp>
#include <oblo/input/input_event.hpp>
#include <oblo/math/vec2i.hpp>
#include <oblo/math/vec2u.hpp>

namespace oblo
{
    struct frame_graph_subgraph;
    class graphics_app;
    class graphics_window_context;
    class input_queue;
    class window_event_processor;

    using native_window_handle = void*;

    enum class window_style : u8
    {
        game,
        app,
    };

    enum class window_cursor_shape : u8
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

    struct graphics_window_initializer
    {
        cstring_view title;
        u32 windowWidth{};
        u32 windowHeight{};
        i32 windowX{};
        i32 windowY{};
        window_style style{window_style::game};
        bool hasPosition{};
        bool isHidden{};
        bool isMaximized{};
        bool isBorderless{};
    };

    enum class hit_test_result
    {
        normal,
        draggable,
        resize_top_left,
        resize_top,
        resize_top_right,
        resize_right,
        resize_bottom_right,
        resize_bottom,
        resize_bottom_left,
        resize_left,

        // Enables Windows 11 snap layouts when hovering the maximize button
        maximize_button,
    };

    using hit_test_fn = function_ref<hit_test_result(const vec2u&)>;
    using modal_loop_fn = function_ref<void()>;

    class graphics_window
    {
    public:
        graphics_window();
        graphics_window(const graphics_window&) = delete;
        graphics_window(graphics_window&&) noexcept;

        ~graphics_window();

        graphics_window& operator=(const graphics_window&) = delete;
        graphics_window& operator=(graphics_window&&) noexcept;

        bool create(const graphics_window_initializer& initializer);
        void destroy();

        bool initialize_graphics();

        bool is_ready() const;
        bool is_open() const;

        bool is_maximized() const;
        bool is_minimized() const;

        void maximize();
        void minimize();
        void restore();
        void bring_to_front();

        bool is_hidden() const;
        void set_hidden(bool hide);

        void set_custom_hit_test(const hit_test_fn& f);
        void set_modal_loop_callback(const modal_loop_fn& f);
        void invoke_modal_loop_callback();

        vec2u get_size() const;
        vec2i get_position() const;
        void set_position(vec2i pos);

        vec2i client_to_screen(vec2i clientPos) const;
        vec2i screen_to_client(vec2i screenPos) const;

        bool is_moving() const;
        void set_moving(bool moving) noexcept
        {
            if (m_isMoving && !moving)
            {
                m_justFinishedMoving = true;
            }
            m_isMoving = moving;
        }

        bool consume_finished_moving() noexcept
        {
            const bool res = m_justFinishedMoving;
            m_justFinishedMoving = false;
            return res;
        }

        void set_captured_button(mouse_key key, bool down) noexcept
        {
            if (down)
            {
                m_capturedButtons.set(key);
            }
            else
            {
                m_capturedButtons.unset(key);
            }
        }

        flags<mouse_key> consume_captured_buttons() noexcept
        {
            const flags<mouse_key> res = m_capturedButtons;
            m_capturedButtons = {};
            return res;
        }

        static vec2i get_cursor_screen_position();
        static bool is_left_mouse_down();
        static void clamp_to_visible_monitor(
            vec2i& screenPos, vec2u& size, u32 titleBarHeight, vec2i fallbackScreenPos);
        static string_view get_clipboard_text(dynamic_array<char>& outBuffer);
        static void set_clipboard_text(string_view text);
        static void set_cursor_shape(window_cursor_shape shape);
        void set_cursor_captured(bool captured);

        void set_output(h32<frame_graph_subgraph> sg, string_view output);

        f32 get_dpi_scale() const;

        native_window_handle get_native_handle() const;

        void set_icon(u32 w, u32 h, span<const byte> data);

        void set_input_queue(input_queue* inputQueue);
        input_queue* get_input_queue() const;

    private:
        friend class graphics_app;
        friend class window_event_processor;
#ifdef _WIN32
        friend struct win32_window_access;
#endif

    private:
        void* m_impl{};
        graphics_window_context* m_graphicsContext{};
        input_queue* m_inputQueue{};
        hit_test_fn m_hitTest{};
        modal_loop_fn m_modalLoopCallback{};
        bool m_isMoving{};
        bool m_justFinishedMoving{};
        bool m_inModalLoopCallback{};
        flags<mouse_key> m_capturedButtons{};
#ifdef _WIN32
        u16 m_highSurrogate{};
#endif
    };
}