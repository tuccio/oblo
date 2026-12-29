#pragma once

#include <oblo/core/dynamic_array.hpp>
#include <oblo/core/memory_pool.hpp>
#include <oblo/core/string/string.hpp>
#include <oblo/core/string/string_view.hpp>
#include <oblo/core/types.hpp>

#include <concepts>
#include <new>
#include <utility>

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

    class undo_stack
    {
    public:
        static constexpr usize default_max_commands = 256;

        undo_stack() = default;
        undo_stack(const undo_stack&) = delete;
        undo_stack(undo_stack&&) = delete;
        ~undo_stack();

        undo_stack& operator=(const undo_stack&) = delete;
        undo_stack& operator=(undo_stack&&) = delete;

        void set_max_commands(usize maxCommands);
        usize get_max_commands() const;

        /// @brief Allocates @p T in the stack's pool, executes it, and pushes it onto the stack, clearing any redo
        /// history.
        template <std::derived_from<undo_command> T, typename... Args>
        void push_and_execute(Args&&... args)
        {
            push_impl<T>(true, std::forward<Args>(args)...);
        }

        /// @brief Allocates @p T in the stack's pool and pushes it as an already-executed command (e.g. after an
        /// interactive drag).
        template <std::derived_from<undo_command> T, typename... Args>
        void push_executed(Args&&... args)
        {
            push_impl<T>(false, std::forward<Args>(args)...);
        }

        bool undo();
        bool redo();

        bool can_undo() const;
        bool can_redo() const;

        string_view next_undo_description() const;
        string_view next_redo_description() const;

        void clear();

        /// @brief Starts grouping subsequent commands into a single history entry (nestable).
        void begin_group(string_view description);
        void end_group();
        bool is_in_group() const;

        usize size() const;
        usize current_index() const;
        string_view description_at(usize idx) const;

        u64 get_version() const;

        void mark_saved();
        bool is_dirty() const;

    private:
        using destroy_fn = void (*)(memory_pool& pool, undo_command* cmd);

        struct command_node
        {
            undo_command* cmd{};
            destroy_fn destroy{};
        };

        struct history_entry
        {
            usize firstCommand{};
            usize commandCount{};
            string description{};
            bool isGroup{};
        };

        struct open_group
        {
            usize firstCommand{};
            string description{};
        };

        template <std::derived_from<undo_command> T, typename... Args>
        void push_impl(bool executeFirst, Args&&... args)
        {
            T* const cmd = new (m_pool.allocate<T>()) T(std::forward<Args>(args)...);
            const command_node node{
                .cmd = cmd,
                .destroy = [](memory_pool& pool, undo_command* ptr) { pool.destroy(static_cast<T*>(ptr)); },
            };
            push_internal(node, executeFirst);
        }

        void push_internal(command_node node, bool executeFirst);
        void destroy_node(command_node& node);
        void destroy_command_range(usize first, usize end);
        void truncate_redo();
        void enforce_limit();
        string_view entry_description(const history_entry& entry) const;

    private:
        memory_pool m_pool;
        dynamic_array<command_node> m_commands;
        dynamic_array<history_entry> m_entries;
        dynamic_array<open_group> m_groupStack;
        usize m_cursor{};
        usize m_savedIndex{};
        bool m_savedIndexValid{true};
        usize m_maxCommands{default_max_commands};
        u64 m_version{};
    };
}
