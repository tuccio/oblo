#pragma once

#include <oblo/core/time/time.hpp>
#include <oblo/core/types.hpp>

namespace oblo
{
    enum class mouse_key : u8
    {
        left,
        right,
        middle,
        enum_max,
    };

    enum class keyboard_key : u8
    {
        a,
        b,
        c,
        d,
        e,
        f,
        g,
        h,
        i,
        j,
        k,
        l,
        m,
        n,
        o,
        p,
        q,
        r,
        s,
        t,
        u,
        v,
        w,
        x,
        y,
        z,
        left_ctrl,
        right_ctrl,
        left_shift,
        right_shift,
        left_super,
        right_super,
        backspace,
        del,
        escape,
        enter,
        space,
        left,
        right,
        up,
        down,
        tab,
        home,
        end,
        num_0,
        num_1,
        num_2,
        num_3,
        num_4,
        num_5,
        num_6,
        num_7,
        num_8,
        num_9,
        minus,
        period,
        f1,
        f2,
        f3,
        f4,
        f5,
        f6,
        f7,
        f8,
        f9,
        f10,
        f11,
        f12,
        enum_max
    };

    enum class input_event_kind : u8
    {
        mouse_move,
        mouse_press,
        mouse_release,
        mouse_wheel,
        keyboard_press,
        keyboard_release,
        text_input,
    };

    struct mouse_move
    {
        f32 x;
        f32 y;
    };

    struct mouse_press
    {
        mouse_key key;
        f32 x;
        f32 y;
    };

    struct mouse_release
    {
        mouse_key key;
        f32 x;
        f32 y;
    };

    struct mouse_wheel
    {
        f32 deltaX;
        f32 deltaY;
        f32 x;
        f32 y;
    };

    struct keyboard_press
    {
        keyboard_key key;
    };

    struct keybard_release
    {
        keyboard_key key;
    };

    struct text_input_event
    {
        u32 codepoint;
    };

    struct input_event
    {
        input_event_kind kind;
        time timestamp;

        union {
            mouse_move mouseMove;
            mouse_press mousePress;
            mouse_release mouseRelease;
            mouse_wheel mouseWheel;
            keyboard_press keyboardPress;
            keybard_release keyboardRelease;
            text_input_event textInput;
        };
    };
}