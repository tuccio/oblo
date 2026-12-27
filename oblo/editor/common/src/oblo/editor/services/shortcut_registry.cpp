#include <oblo/editor/services/shortcut_registry.hpp>

#include <oblo/core/string/string_builder.hpp>
#include <oblo/ui/ui.hpp>

namespace oblo::editor
{
    namespace
    {
#ifdef __APPLE__
        constexpr string_view g_primaryModLabel = "Cmd";
#else
        constexpr string_view g_primaryModLabel = "Ctrl";
#endif
    }

    string_view shortcut_scope_name(shortcut_scope scope)
    {
        switch (scope)
        {
        case shortcut_scope::global:
            return "Global";
        case shortcut_scope::scene_editor:
            return "Scene Editor";
        case shortcut_scope::viewport:
            return "Viewport";
        case shortcut_scope::hierarchy:
            return "Hierarchy";
        case shortcut_scope::material_editor:
            return "Material Editor";
        case shortcut_scope::node_editor:
            return "Node Editor";
        }
        return "Other";
    }

    shortcut_registry::shortcut_registry()
    {
        register_defaults();
    }

    void shortcut_registry::register_defaults()
    {
        m_bindings.clear();

        auto make = [](string_view id, shortcut_scope scope, key_chord chord, key_chord altChord = {})
        {
            return shortcut_binding{
                .id = id,
                .display = format_chord(chord),
                .scope = scope,
                .chord = chord,
                .altChord = altChord,
                .defaultChord = chord,
                .defaultAltChord = altChord,
            };
        };

        // Global
        register_binding(
            make(shortcuts::command_palette, shortcut_scope::global, {.key = keyboard_key::p, .ctrl = true}));

        // Scene Editor (also reused by Material / Node editors when focused)
        register_binding(make(shortcuts::undo, shortcut_scope::scene_editor, {.key = keyboard_key::z, .ctrl = true}));
        register_binding(make(shortcuts::redo,
            shortcut_scope::scene_editor,
            {.key = keyboard_key::y, .ctrl = true},
            {.key = keyboard_key::z, .ctrl = true, .shift = true}));
        register_binding(make(shortcuts::play_mode, shortcut_scope::scene_editor, {.key = keyboard_key::f5}));
        register_binding(make(shortcuts::stop_play_mode, shortcut_scope::scene_editor, {.key = keyboard_key::f8}));

        // Viewport
        register_binding(make(shortcuts::gizmo_translate, shortcut_scope::viewport, {.key = keyboard_key::w}));
        register_binding(make(shortcuts::gizmo_rotate, shortcut_scope::viewport, {.key = keyboard_key::e}));
        register_binding(make(shortcuts::gizmo_scale, shortcut_scope::viewport, {.key = keyboard_key::r}));
        register_binding(make(shortcuts::frame_selected, shortcut_scope::viewport, {.key = keyboard_key::f}));
        register_binding(make(shortcuts::toggle_fullscreen, shortcut_scope::viewport, {.key = keyboard_key::f11}));
        register_binding(make(shortcuts::eject_play_mode, shortcut_scope::viewport, {.key = keyboard_key::escape}));

        // Hierarchy
        register_binding(make(shortcuts::hierarchy_rename, shortcut_scope::hierarchy, {.key = keyboard_key::f2}));
        register_binding(make(shortcuts::hierarchy_delete, shortcut_scope::hierarchy, {.key = keyboard_key::del}));
    }

    void shortcut_registry::register_binding(shortcut_binding binding)
    {
        if (binding.display.empty() && binding.chord.is_valid())
        {
            binding.display = format_chord(binding.chord);
        }

        for (auto& existing : m_bindings)
        {
            if (existing.id == binding.id)
            {
                existing = std::move(binding);
                return;
            }
        }
        m_bindings.push_back(std::move(binding));
    }

    bool shortcut_registry::rebind(string_view id, const key_chord& chord)
    {
        if (!chord.is_valid())
        {
            return false;
        }

        for (auto& b : m_bindings)
        {
            if (b.id == id)
            {
                b.chord = chord;
                b.altChord = {};
                b.display = format_chord(chord);
                return true;
            }
        }
        return false;
    }

    bool shortcut_registry::reset_binding(string_view id)
    {
        for (auto& b : m_bindings)
        {
            if (b.id == id)
            {
                b.chord = b.defaultChord;
                b.altChord = b.defaultAltChord;
                b.display = format_chord(b.chord);
                return true;
            }
        }
        return false;
    }

    bool shortcut_registry::is_modified(string_view id) const
    {
        const auto* b = find(id);
        return b && (b->chord != b->defaultChord || b->altChord != b->defaultAltChord);
    }

    const shortcut_binding* shortcut_registry::find(string_view id) const
    {
        for (const auto& b : m_bindings)
        {
            if (b.id == id)
            {
                return &b;
            }
        }
        return nullptr;
    }

    string_view shortcut_registry::get_display(string_view id) const
    {
        const auto* b = find(id);
        return b ? string_view{b->display} : string_view{};
    }

    span<const shortcut_binding> shortcut_registry::get_all() const
    {
        return m_bindings;
    }

    bool shortcut_registry::matches_chord(const ui::context& uiCtx, const key_chord& chord)
    {
        if (!chord.is_valid())
        {
            return false;
        }

        const bool primaryDown = uiCtx.primary_mod_down();
        const bool shiftDown = uiCtx.key_down(keyboard_key::left_shift) || uiCtx.key_down(keyboard_key::right_shift);

        return primaryDown == chord.ctrl && shiftDown == chord.shift && uiCtx.key_pressed_this_frame(chord.key);
    }

    bool shortcut_registry::is_triggered(const ui::context& uiCtx, string_view id) const
    {
        if (uiCtx.want_capture_keyboard())
        {
            return false;
        }

        const auto* b = find(id);
        if (!b)
        {
            return false;
        }

        return matches_chord(uiCtx, b->chord) || matches_chord(uiCtx, b->altChord);
    }

    bool shortcut_registry::is_triggered(
        span<const input_event> events, string_view id, bool ctrlDown, bool shiftDown) const
    {
        const auto* b = find(id);
        if (!b)
        {
            return false;
        }

        auto matches = [&](const key_chord& chord) noexcept
        {
            if (!chord.is_valid() || chord.ctrl != ctrlDown || chord.shift != shiftDown)
            {
                return false;
            }

            for (const input_event& e : events)
            {
                if (e.kind == input_event_kind::keyboard_press && e.keyboardPress.key == chord.key)
                {
                    return true;
                }
            }

            return false;
        };

        return matches(b->chord) || matches(b->altChord);
    }

    bool shortcut_registry::is_modifier_key(keyboard_key key)
    {
        return key == keyboard_key::left_ctrl || key == keyboard_key::right_ctrl || key == keyboard_key::left_shift ||
            key == keyboard_key::right_shift;
    }

    string_view shortcut_registry::key_name(keyboard_key key)
    {
        switch (key)
        {
        case keyboard_key::a:
            return "A";
        case keyboard_key::b:
            return "B";
        case keyboard_key::c:
            return "C";
        case keyboard_key::d:
            return "D";
        case keyboard_key::e:
            return "E";
        case keyboard_key::f:
            return "F";
        case keyboard_key::g:
            return "G";
        case keyboard_key::h:
            return "H";
        case keyboard_key::i:
            return "I";
        case keyboard_key::j:
            return "J";
        case keyboard_key::k:
            return "K";
        case keyboard_key::l:
            return "L";
        case keyboard_key::m:
            return "M";
        case keyboard_key::n:
            return "N";
        case keyboard_key::o:
            return "O";
        case keyboard_key::p:
            return "P";
        case keyboard_key::q:
            return "Q";
        case keyboard_key::r:
            return "R";
        case keyboard_key::s:
            return "S";
        case keyboard_key::t:
            return "T";
        case keyboard_key::u:
            return "U";
        case keyboard_key::v:
            return "V";
        case keyboard_key::w:
            return "W";
        case keyboard_key::x:
            return "X";
        case keyboard_key::y:
            return "Y";
        case keyboard_key::z:
            return "Z";
        case keyboard_key::f1:
            return "F1";
        case keyboard_key::f2:
            return "F2";
        case keyboard_key::f3:
            return "F3";
        case keyboard_key::f4:
            return "F4";
        case keyboard_key::f5:
            return "F5";
        case keyboard_key::f6:
            return "F6";
        case keyboard_key::f7:
            return "F7";
        case keyboard_key::f8:
            return "F8";
        case keyboard_key::f9:
            return "F9";
        case keyboard_key::f10:
            return "F10";
        case keyboard_key::f11:
            return "F11";
        case keyboard_key::f12:
            return "F12";
        case keyboard_key::del:
            return "Del";
        case keyboard_key::backspace:
            return "Backspace";
        case keyboard_key::enter:
            return "Enter";
        case keyboard_key::escape:
            return "Esc";
        case keyboard_key::tab:
            return "Tab";
        case keyboard_key::space:
            return "Space";
        case keyboard_key::up:
            return "Up";
        case keyboard_key::down:
            return "Down";
        case keyboard_key::left:
            return "Left";
        case keyboard_key::right:
            return "Right";
        default:
            return "Key";
        }
    }

    string shortcut_registry::format_chord(const key_chord& chord)
    {
        if (!chord.is_valid())
        {
            return {};
        }

        string_builder sb;
        if (chord.ctrl)
        {
            sb.append(g_primaryModLabel).append("+");
        }
        if (chord.shift)
        {
            sb.append("Shift+");
        }
        sb.append(key_name(chord.key));
        return string{sb.view()};
    }
}
