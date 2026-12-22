#pragma once

#include <oblo/core/unique_ptr.hpp>

namespace oblo::editor
{
    struct window_update_context;

    class frame_capture_window final
    {
    public:
        frame_capture_window();
        frame_capture_window(const frame_capture_window&) = delete;
        frame_capture_window(frame_capture_window&&) = delete;
        ~frame_capture_window();

        bool init(const window_update_context&);
        bool update(const window_update_context&);

    private:
        struct impl;
        unique_ptr<impl> m_impl;
    };
}
