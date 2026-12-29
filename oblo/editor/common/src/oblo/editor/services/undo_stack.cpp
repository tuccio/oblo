#include <oblo/editor/services/undo_stack.hpp>

#include <oblo/core/debug.hpp>

namespace oblo::editor
{
    undo_stack::~undo_stack()
    {
        destroy_command_range(0, m_commands.size());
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

    void undo_stack::push_internal(command_node node, bool executeFirst)
    {
        if (executeFirst)
        {
            node.ops->execute(node.cmd);
        }

        if (!m_groupStack.empty())
        {
            truncate_redo();
            m_commands.push_back(node);
            return;
        }

        truncate_redo();

        if (m_cursor > 0 && !m_entries[m_cursor - 1].isGroup)
        {
            const auto& prevNode = m_commands[m_entries[m_cursor - 1].firstCommand];
            if (prevNode.type == node.type && prevNode.ops->merge_with &&
                prevNode.ops->merge_with(prevNode.cmd, node.cmd))
            {
                destroy_node(node);
                ++m_version;
                return;
            }
        }

        const usize firstCommand = m_commands.size();
        m_commands.push_back(node);
        m_entries.push_back({
            .firstCommand = firstCommand,
            .commandCount = 1,
            .isGroup = false,
        });
        m_cursor = m_entries.size();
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
        const auto& entry = m_entries[m_cursor];
        for (usize i = entry.commandCount; i > 0; --i)
        {
            const auto& node = m_commands[entry.firstCommand + i - 1];
            node.ops->undo(node.cmd);
        }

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

        const auto& entry = m_entries[m_cursor];
        for (usize i = 0; i < entry.commandCount; ++i)
        {
            const auto& node = m_commands[entry.firstCommand + i];
            node.ops->redo(node.cmd);
        }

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
        return m_cursor < m_entries.size() && m_groupStack.empty();
    }

    string_view undo_stack::next_undo_description() const
    {
        return can_undo() ? entry_description(m_entries[m_cursor - 1]) : string_view{};
    }

    string_view undo_stack::next_redo_description() const
    {
        return can_redo() ? entry_description(m_entries[m_cursor]) : string_view{};
    }

    void undo_stack::clear()
    {
        destroy_command_range(0, m_commands.size());
        m_commands.clear();
        m_entries.clear();
        m_groupStack.clear();
        m_cursor = 0;
        m_savedIndex = 0;
        m_savedIndexValid = true;
        ++m_version;
    }

    void undo_stack::begin_group(string_view description)
    {
        const usize firstCommand = m_groupStack.empty()
            ? (m_cursor < m_entries.size() ? m_entries[m_cursor].firstCommand : m_commands.size())
            : m_commands.size();
        m_groupStack.push_back({
            .firstCommand = firstCommand,
            .description = string{description},
        });
    }

    void undo_stack::end_group()
    {
        OBLO_ASSERT(!m_groupStack.empty());
        if (m_groupStack.empty())
        {
            return;
        }

        open_group group = std::move(m_groupStack.back());
        m_groupStack.pop_back();

        // Nested groups flatten into the outermost group's command range.
        if (!m_groupStack.empty())
        {
            return;
        }

        if (m_commands.size() <= group.firstCommand)
        {
            return;
        }

        const usize commandCount = m_commands.size() - group.firstCommand;
        m_entries.push_back({
            .firstCommand = group.firstCommand,
            .commandCount = commandCount,
            .description = std::move(group.description),
            .isGroup = true,
        });
        m_cursor = m_entries.size();
        enforce_limit();
        ++m_version;
    }

    bool undo_stack::is_in_group() const
    {
        return !m_groupStack.empty();
    }

    usize undo_stack::size() const
    {
        return m_entries.size();
    }

    usize undo_stack::current_index() const
    {
        return m_cursor;
    }

    string_view undo_stack::description_at(usize idx) const
    {
        OBLO_ASSERT(idx < m_entries.size());
        return entry_description(m_entries[idx]);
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

    void undo_stack::destroy_node(command_node& node)
    {
        if (node.cmd && node.ops)
        {
            node.ops->destroy(m_pool, node.cmd);
            node.cmd = nullptr;
            node.ops = nullptr;
            node.type = {};
        }
    }

    void undo_stack::destroy_command_range(usize first, usize end)
    {
        for (usize i = first; i < end; ++i)
        {
            destroy_node(m_commands[i]);
        }
    }

    void undo_stack::truncate_redo()
    {
        if (m_cursor < m_entries.size())
        {
            if (m_savedIndexValid && m_savedIndex > m_cursor)
            {
                m_savedIndexValid = false;
            }

            const usize firstToRemove = m_entries[m_cursor].firstCommand;
            destroy_command_range(firstToRemove, m_commands.size());
            m_commands.resize(firstToRemove);
            m_entries.resize(m_cursor);
        }
    }

    void undo_stack::enforce_limit()
    {
        if (m_maxCommands == 0 || m_entries.size() <= m_maxCommands)
        {
            return;
        }

        const usize toRemove = m_entries.size() - m_maxCommands;
        const usize commandsToRemove = m_entries[toRemove].firstCommand;

        destroy_command_range(0, commandsToRemove);
        m_commands.erase(m_commands.begin(), m_commands.begin() + commandsToRemove);
        m_entries.erase(m_entries.begin(), m_entries.begin() + toRemove);

        for (auto& entry : m_entries)
        {
            entry.firstCommand -= commandsToRemove;
        }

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

    string_view undo_stack::entry_description(const history_entry& entry) const
    {
        if (entry.isGroup)
        {
            return entry.description;
        }

        OBLO_ASSERT(entry.commandCount == 1);
        const auto& node = m_commands[entry.firstCommand];
        return node.ops->description(node.cmd);
    }
}
