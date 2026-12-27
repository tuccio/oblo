#pragma once

#include <oblo/core/dynamic_array.hpp>
#include <oblo/core/span.hpp>
#include <oblo/core/string/string.hpp>
#include <oblo/core/string/string_view.hpp>
#include <oblo/input/input_event.hpp>

namespace oblo::ui
{
    class context;
}

namespace oblo::editor
{
    enum class shortcut_scope : u8
    {
        global,
        scene_editor,
        viewport,
        hierarchy,
        material_editor,
        node_editor,
    };

    string_view shortcut_scope_name(shortcut_scope scope);

    struct key_chord
    {
        keyboard_key key{};
        bool ctrl{};
        bool shift{};

        constexpr bool is_valid() const noexcept
        {
            return key != keyboard_key{};
        }

        constexpr bool operator==(const key_chord& other) const noexcept = default;
    };

    struct shortcut_binding
    {
        string_view id{};
        string display{};
        shortcut_scope scope{shortcut_scope::global};
        key_chord chord{};
        key_chord altChord{};
        key_chord defaultChord{};
        key_chord defaultAltChord{};
    };

    namespace shortcuts
    {
        inline constexpr string_view command_palette = "editor.command_palette";
        inline constexpr string_view undo = "edit.undo";
        inline constexpr string_view redo = "edit.redo";
        inline constexpr string_view play_mode = "scene_editor.play_mode";
        inline constexpr string_view stop_play_mode = "scene_editor.stop_play_mode";
        inline constexpr string_view gizmo_translate = "viewport.gizmo_translate";
        inline constexpr string_view gizmo_rotate = "viewport.gizmo_rotate";
        inline constexpr string_view gizmo_scale = "viewport.gizmo_scale";
        inline constexpr string_view frame_selected = "viewport.frame_selected";
        inline constexpr string_view toggle_fullscreen = "viewport.toggle_fullscreen";
        inline constexpr string_view eject_play_mode = "viewport.eject_play_mode";
        inline constexpr string_view hierarchy_rename = "hierarchy.rename";
        inline constexpr string_view hierarchy_delete = "hierarchy.delete";
    }

    class shortcut_registry
    {
    public:
        shortcut_registry();

        void register_defaults();
        void register_binding(shortcut_binding binding);

        bool rebind(string_view id, const key_chord& chord);
        bool reset_binding(string_view id);
        bool is_modified(string_view id) const;

        const shortcut_binding* find(string_view id) const;
        string_view get_display(string_view id) const;
        span<const shortcut_binding> get_all() const;

        /// @brief Returns true if the binding's chord (or altChord) was pressed this frame
        /// and keyboard input is not captured by a text widget.
        bool is_triggered(const ui::context& uiCtx, string_view id) const;

        /// @brief Returns true if the binding's chord (or altChord) matches any key-press in raw input events.
        bool is_triggered(span<const input_event> events, string_view id, bool ctrlDown, bool shiftDown) const;

        static string format_chord(const key_chord& chord);
        static string_view key_name(keyboard_key key);
        static bool is_modifier_key(keyboard_key key);

    private:
        static bool matches_chord(const ui::context& uiCtx, const key_chord& chord);

    private:
        dynamic_array<shortcut_binding> m_bindings;
    };
}
