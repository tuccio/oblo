#pragma once

namespace oblo::editor
{
    struct window_update_context;
    class ui_shell;
    class undo_stack;

    class history_window final
    {
    public:
        ~history_window();

        bool init(const window_update_context& ctx);
        bool update(const window_update_context& ctx);

    private:
        undo_stack* m_undoStack{};
        ui_shell* m_shell{};
    };
}
