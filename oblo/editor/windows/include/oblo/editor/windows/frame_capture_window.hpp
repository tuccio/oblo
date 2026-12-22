#pragma once

#include <oblo/core/unique_ptr.hpp>

namespace oblo::editor
{
    struct window_update_context;

    class profiler_window final
    {
    public:
        profiler_window();
        profiler_window(const profiler_window&) = delete;
        profiler_window(profiler_window&&) = delete;
        ~profiler_window();

        bool init(const window_update_context&);
        bool update(const window_update_context&);

    private:
        struct impl;
        unique_ptr<impl> m_impl;
    };
}
