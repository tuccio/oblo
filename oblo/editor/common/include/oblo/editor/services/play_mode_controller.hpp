#pragma once

namespace oblo::editor
{
    class play_mode_controller
    {
    public:
        virtual ~play_mode_controller() = default;

        virtual bool is_playing() const = 0;
        virtual void start_play() = 0;
        virtual void stop_play() = 0;
    };
}
