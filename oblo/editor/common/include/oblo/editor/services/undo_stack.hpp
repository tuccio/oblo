#pragma once

#include <oblo/core/dynamic_array.hpp>
#include <oblo/core/string/string.hpp>
#include <oblo/core/string/string_view.hpp>
#include <oblo/core/types.hpp>
#include <oblo/core/unique_ptr.hpp>

namespace oblo::editor
{
    class undo_command
    {
    public:
        virtual ~undo_command() = default;

        virtual void execute() = 0;
        virtual void undo() = 0;
        virtual void redo()
        {
            execute();
        }

        virtual string_view description() const = 0;

        /// @brief Optionally merges a newer command into this one (e.g. consecutive edits of the same field).
        /// @return True if merged (the caller should discard @p other); false otherwise.
        virtual bool merge_with(const undo_command& other)
        {
            (void) other;
            return false;
        }
    };

    class compound_command final : public undo_command
    {
    public:
        explicit compound_command(string_view description);

        void add(unique_ptr<undo_command> cmd);
        bool empty() const;

        void execute() override;
        void undo() override;
        void redo() override;
        string_view description() const override;

    private:
        string m_description;
        dynamic_array<unique_ptr<undo_command>> m_commands;
    };

    class undo_stack
    {
    public:
        static constexpr usize default_max_commands = 256;

        undo_stack() = default;
        undo_stack(const undo_stack&) = delete;
        undo_stack(undo_stack&&) noexcept = default;
        ~undo_stack() = default;

        undo_stack& operator=(const undo_stack&) = delete;
        undo_stack& operator=(undo_stack&&) noexcept = default;

        void set_max_commands(usize maxCommands);
        usize get_max_commands() const;

        /// @brief Executes @p cmd and pushes it onto the stack, clearing any redo history.
        void push_and_execute(unique_ptr<undo_command> cmd);

        /// @brief Pushes an already-executed command onto the stack (e.g. committed after an interactive drag).
        void push_executed(unique_ptr<undo_command> cmd);

        bool undo();
        bool redo();

        bool can_undo() const;
        bool can_redo() const;

        string_view next_undo_description() const;
        string_view next_redo_description() const;

        void clear();

        /// @brief Starts grouping subsequent commands into a single compound command (nestable).
        void begin_group(string_view description);
        void end_group();
        bool is_in_group() const;

        usize size() const;
        usize current_index() const;
        const undo_command& command_at(usize idx) const;

        u64 get_version() const;

        void mark_saved();
        bool is_dirty() const;

    private:
        void push_internal(unique_ptr<undo_command> cmd, bool executeFirst);
        void truncate_redo();
        void enforce_limit();

    private:
        dynamic_array<unique_ptr<undo_command>> m_commands;
        usize m_cursor{};
        usize m_savedIndex{};
        bool m_savedIndexValid{true};
        usize m_maxCommands{default_max_commands};
        u64 m_version{};

        struct open_group
        {
            unique_ptr<compound_command> command;
        };

        dynamic_array<open_group> m_groupStack;
    };
}
