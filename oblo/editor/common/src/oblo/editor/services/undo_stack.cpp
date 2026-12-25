#include <oblo/editor/services/undo_stack.hpp>

#include <oblo/core/debug.hpp>

namespace oblo::editor
{
    compound_command::compound_command(string_view description) : m_description{description} {}

    void compound_command::add(unique_ptr<undo_command> cmd)
    {
        if (cmd)
        {
            m_commands.push_back(std::move(cmd));
        }
    }

    bool compound_command::empty() const
    {
        return m_commands.empty();
    }

    void compound_command::execute()
    {
        for (auto& cmd : m_commands)
        {
            cmd->execute();
        }
    }

    void compound_command::undo()
    {
        for (usize i = m_commands.size(); i > 0; --i)
        {
            m_commands[i - 1]->undo();
        }
    }

    void compound_command::redo()
    {
        for (auto& cmd : m_commands)
        {
            cmd->redo();
        }
    }

    string_view compound_command::description() const
    {
        return m_description;
    }

    void undo_stack::set_max_commands(usize maxCommands)
    {
        m_maxCommands = maxCommands;
        enforce_limit();
    }

    usize undo_stack::get_max_commands() const
    {
        return m_maxCommands;
    }

    void undo_stack::push_and_execute(unique_ptr<undo_command> cmd)
    {
        if (!cmd)
        {
            return;
        }

        push_internal(std::move(cmd), true);
    }

    void undo_stack::push_executed(unique_ptr<undo_command> cmd)
    {
        if (!cmd)
        {
            return;
        }

        push_internal(std::move(cmd), false);
    }

    void undo_stack::push_internal(unique_ptr<undo_command> cmd, bool executeFirst)
    {
        if (executeFirst)
        {
            cmd->execute();
        }

        if (!m_groupStack.empty())
        {
            m_groupStack.back().command->add(std::move(cmd));
            return;
        }

        truncate_redo();

        if (m_cursor > 0 && m_commands[m_cursor - 1]->merge_with(*cmd))
        {
            ++m_version;
            return;
        }

        m_commands.push_back(std::move(cmd));
        m_cursor = m_commands.size();
        enforce_limit();
        ++m_version;
    }

    bool undo_stack::undo()
    {
        OBLO_ASSERT(m_groupStack.empty());
        if (!can_undo() || !m_groupStack.empty())
        {
            return false;
        }

        --m_cursor;
        m_commands[m_cursor]->undo();
        ++m_version;
        return true;
    }

    bool undo_stack::redo()
    {
        OBLO_ASSERT(m_groupStack.empty());
        if (!can_redo() || !m_groupStack.empty())
        {
            return false;
        }

        m_commands[m_cursor]->redo();
        ++m_cursor;
        ++m_version;
        return true;
    }

    bool undo_stack::can_undo() const
    {
        return m_cursor > 0 && m_groupStack.empty();
    }

    bool undo_stack::can_redo() const
    {
        return m_cursor < m_commands.size() && m_groupStack.empty();
    }

    string_view undo_stack::next_undo_description() const
    {
        return can_undo() ? m_commands[m_cursor - 1]->description() : string_view{};
    }

    string_view undo_stack::next_redo_description() const
    {
        return can_redo() ? m_commands[m_cursor]->description() : string_view{};
    }

    void undo_stack::clear()
    {
        m_commands.clear();
        m_groupStack.clear();
        m_cursor = 0;
        m_savedIndex = 0;
        m_savedIndexValid = true;
        ++m_version;
    }

    void undo_stack::begin_group(string_view description)
    {
        m_groupStack.push_back({.command = allocate_unique<compound_command>(description)});
    }

    void undo_stack::end_group()
    {
        OBLO_ASSERT(!m_groupStack.empty());
        if (m_groupStack.empty())
        {
            return;
        }

        auto group = std::move(m_groupStack.back().command);
        m_groupStack.pop_back();

        if (!group->empty())
        {
            // Sub-commands were already executed as they were added.
            push_internal(std::move(group), false);
        }
    }

    bool undo_stack::is_in_group() const
    {
        return !m_groupStack.empty();
    }

    usize undo_stack::size() const
    {
        return m_commands.size();
    }

    usize undo_stack::current_index() const
    {
        return m_cursor;
    }

    const undo_command& undo_stack::command_at(usize idx) const
    {
        OBLO_ASSERT(idx < m_commands.size());
        return *m_commands[idx];
    }

    u64 undo_stack::get_version() const
    {
        return m_version;
    }

    void undo_stack::mark_saved()
    {
        m_savedIndex = m_cursor;
        m_savedIndexValid = true;
    }

    bool undo_stack::is_dirty() const
    {
        return !m_savedIndexValid || m_cursor != m_savedIndex;
    }

    void undo_stack::truncate_redo()
    {
        if (m_cursor < m_commands.size())
        {
            if (m_savedIndexValid && m_savedIndex > m_cursor)
            {
                m_savedIndexValid = false;
            }

            m_commands.resize(m_cursor);
        }
    }

    void undo_stack::enforce_limit()
    {
        if (m_maxCommands == 0 || m_commands.size() <= m_maxCommands)
        {
            return;
        }

        const usize toRemove = m_commands.size() - m_maxCommands;
        m_commands.erase(m_commands.begin(), m_commands.begin() + toRemove);
        m_cursor = m_cursor > toRemove ? m_cursor - toRemove : 0;

        if (m_savedIndexValid)
        {
            if (m_savedIndex < toRemove)
            {
                m_savedIndexValid = false;
            }
            else
            {
                m_savedIndex -= toRemove;
            }
        }
    }
}
