#pragma once

#include <oblo/core/span.hpp>
#include <oblo/core/string/string_view.hpp>
#include <oblo/editor/services/shortcut_registry.hpp>
#include <oblo/input/input_event.hpp>

namespace oblo::editor
{
    // Single owner of Play Mode input capture state, raw modifier tracking,
    // and gating of editor UI input events.
    class input_capture
    {
    public:
        bool is_captured() const noexcept
        {
            return m_captured;
        }

        void request_capture() noexcept
        {
            m_captured = true;
        }

        void release_capture() noexcept
        {
            m_captured = false;
            m_gameWantsCursor = false;
        }

        bool game_wants_cursor() const noexcept
        {
            return m_gameWantsCursor;
        }

        void set_game_wants_cursor(bool wants) noexcept
        {
            m_gameWantsCursor = wants;
        }

        // Tracks modifier state from raw OS events, releases capture if the eject
        // shortcut is pressed, and returns the span to pass to editor UI (empty when captured).
        span<const input_event> filter_editor_events(
            span<const input_event> rawEvents, const shortcut_registry* shortcuts, string_view ejectShortcutId) noexcept
        {
            for (const input_event& e : rawEvents)
            {
                if (e.kind == input_event_kind::keyboard_press)
                {
                    if (e.keyboardPress.key == keyboard_key::left_ctrl ||
                        e.keyboardPress.key == keyboard_key::right_ctrl)
                    {
                        m_ctrlDown = true;
                    }
                    else if (e.keyboardPress.key == keyboard_key::left_shift ||
                        e.keyboardPress.key == keyboard_key::right_shift)
                    {
                        m_shiftDown = true;
                    }
                }
                else if (e.kind == input_event_kind::keyboard_release)
                {
                    if (e.keyboardRelease.key == keyboard_key::left_ctrl ||
                        e.keyboardRelease.key == keyboard_key::right_ctrl)
                    {
                        m_ctrlDown = false;
                    }
                    else if (e.keyboardRelease.key == keyboard_key::left_shift ||
                        e.keyboardRelease.key == keyboard_key::right_shift)
                    {
                        m_shiftDown = false;
                    }
                }
            }

            if (m_captured)
            {
                if (shortcuts && shortcuts->is_triggered(rawEvents, ejectShortcutId, m_ctrlDown, m_shiftDown))
                {
                    m_captured = false;
                }
                return {};
            }

            return rawEvents;
        }

    private:
        bool m_captured{};
        bool m_gameWantsCursor{};
        bool m_ctrlDown{};
        bool m_shiftDown{};
    };
}
