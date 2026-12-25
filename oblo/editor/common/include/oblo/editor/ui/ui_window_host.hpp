#pragma once

#include <oblo/core/handle.hpp>
#include <oblo/core/invoke/function_ref.hpp>
#include <oblo/core/string/cstring_view.hpp>
#include <oblo/core/string/string_view.hpp>
#include <oblo/core/unique_ptr.hpp>
#include <oblo/math/vec2i.hpp>
#include <oblo/math/vec2u.hpp>

namespace oblo
{
    class input_queue;
    struct frame_graph_subgraph;
}

namespace oblo::editor
{
    class ui_native_window
    {
    public:
        virtual ~ui_native_window() = default;

        virtual void destroy() = 0;

        virtual bool is_open() const = 0;
        virtual bool is_ready() const = 0;
        virtual bool is_minimized() const = 0;
        virtual bool is_maximized() const = 0;
        virtual bool is_moving() const = 0;
        virtual bool consume_finished_moving() = 0;

        virtual void minimize() = 0;
        virtual void maximize() = 0;
        virtual void restore() = 0;
        virtual void bring_to_front() = 0;

        virtual vec2u get_size() const = 0;
        virtual f32 get_dpi_scale() const = 0;

        virtual vec2i client_to_screen(vec2i clientPos) const = 0;
        virtual vec2i screen_to_client(vec2i screenPos) const = 0;

        virtual void set_input_queue(input_queue* queue) = 0;
        virtual void set_output(h32<frame_graph_subgraph> sg, string_view output) = 0;
        virtual void set_modal_loop_callback(function_ref<void()> fn) = 0;
    };

    class ui_window_host
    {
    public:
        virtual ~ui_window_host() = default;

        virtual ui_native_window* get_main_window() = 0;

        virtual unique_ptr<ui_native_window> create_window(
            cstring_view title, vec2i screenPos, vec2u size, f32 titleBarHeight, f32 rightButtonsWidth) = 0;

        virtual vec2i get_cursor_screen_position() const = 0;
    };
}
