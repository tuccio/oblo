#pragma once

namespace oblo::editor
{
    struct window_update_context;
    class undo_stack;

    class history_window final
    {
    public:
        bool init(const window_update_context& ctx);
        bool update(const window_update_context& ctx);

    private:
        undo_stack* m_undoStack{};
    };
}
