#pragma once

#include <oblo/core/dynamic_array.hpp>
#include <oblo/core/memory_pool.hpp>
#include <oblo/core/string/string.hpp>
#include <oblo/core/string/string_view.hpp>
#include <oblo/core/type_id.hpp>
#include <oblo/core/types.hpp>

#include <concepts>
#include <new>
#include <utility>

namespace oblo::editor
{
    template <typename T>
    concept undo_command_type = requires(T& cmd, const T& constCmd) {
        { cmd.execute() } -> std::same_as<void>;
        { cmd.undo() } -> std::same_as<void>;
        { constCmd.description() } -> std::convertible_to<string_view>;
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
        template <undo_command_type T, typename... Args>
        void push_and_execute(Args&&... args)
        {
            push_impl<T>(true, std::forward<Args>(args)...);
        }

        /// @brief Allocates @p T in the stack's pool and pushes it as an already-executed command (e.g. after an
        /// interactive drag).
        template <undo_command_type T, typename... Args>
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
        struct command_ops
        {
            void (*execute)(void* cmd);
            void (*undo)(void* cmd);
            void (*redo)(void* cmd);
            string_view (*description)(const void* cmd);
            bool (*merge_with)(void* cmd, const void* other);
            void (*destroy)(memory_pool& pool, void* cmd);
        };

        struct command_node
        {
            void* cmd{};
            const command_ops* ops{};
            type_id type{};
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

        template <typename T>
        static const command_ops* get_command_ops()
        {
            static constexpr command_ops ops{
                .execute = [](void* ptr) { static_cast<T*>(ptr)->execute(); },
                .undo = [](void* ptr) { static_cast<T*>(ptr)->undo(); },
                .redo =
                    [](void* ptr)
                {
                    if constexpr (requires(T& cmd) { cmd.redo(); })
                    {
                        static_cast<T*>(ptr)->redo();
                    }
                    else
                    {
                        static_cast<T*>(ptr)->execute();
                    }
                },
                .description = [](const void* ptr) -> string_view { return static_cast<const T*>(ptr)->description(); },
                .merge_with = []() -> bool (*)(void*, const void*)
                {
                    if constexpr (requires(T& cmd, const T& other) {
                                      { cmd.merge_with(other) } -> std::convertible_to<bool>;
                                  })
                    {
                        return [](void* ptr, const void* other)
                        { return static_cast<T*>(ptr)->merge_with(*static_cast<const T*>(other)); };
                    }
                    else
                    {
                        return nullptr;
                    }
                }(),
                .destroy = [](memory_pool& pool, void* ptr) { pool.destroy(static_cast<T*>(ptr)); },
            };

            return &ops;
        }

        template <undo_command_type T, typename... Args>
        void push_impl(bool executeFirst, Args&&... args)
        {
            T* const cmd = new (m_pool.allocate<T>()) T(std::forward<Args>(args)...);
            const command_node node{
                .cmd = cmd,
                .ops = get_command_ops<T>(),
                .type = get_type_id<T>(),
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
