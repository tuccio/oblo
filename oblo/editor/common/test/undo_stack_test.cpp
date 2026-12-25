#include <gtest/gtest.h>

#include <oblo/core/string/string.hpp>
#include <oblo/editor/services/undo_stack.hpp>

namespace oblo::editor
{
    namespace
    {
        class set_value_command final : public undo_command
        {
        public:
            set_value_command(int& target, int before, int after, string_view desc = "Set Value") :
                m_target{target}, m_before{before}, m_after{after}, m_desc{desc}
            {
            }

            void execute() override
            {
                m_target = m_after;
            }

            void undo() override
            {
                m_target = m_before;
            }

            string_view description() const override
            {
                return m_desc;
            }

            bool merge_with(const undo_command& other) override
            {
                const auto* rhs = dynamic_cast<const set_value_command*>(&other);
                if (!rhs || &rhs->m_target != &m_target || m_desc != rhs->m_desc)
                {
                    return false;
                }
                m_after = rhs->m_after;
                return true;
            }

        private:
            int& m_target;
            int m_before;
            int m_after;
            string m_desc;
        };
    }

    TEST(undo_stack, push_undo_redo_and_truncate)
    {
        undo_stack stack;
        int value = 0;

        EXPECT_FALSE(stack.can_undo());
        EXPECT_FALSE(stack.can_redo());
        EXPECT_FALSE(stack.is_dirty());

        stack.push_and_execute(allocate_unique<set_value_command>(value, 0, 10, "A"));
        EXPECT_EQ(value, 10);
        EXPECT_TRUE(stack.can_undo());
        EXPECT_FALSE(stack.can_redo());
        EXPECT_TRUE(stack.is_dirty());
        EXPECT_EQ(stack.next_undo_description(), "A");

        stack.push_and_execute(allocate_unique<set_value_command>(value, 10, 20, "B"));
        EXPECT_EQ(value, 20);
        EXPECT_EQ(stack.size(), 2u);

        EXPECT_TRUE(stack.undo());
        EXPECT_EQ(value, 10);
        EXPECT_TRUE(stack.can_redo());
        EXPECT_EQ(stack.next_redo_description(), "B");

        stack.push_and_execute(allocate_unique<set_value_command>(value, 10, 30, "C"));
        EXPECT_EQ(value, 30);
        EXPECT_FALSE(stack.can_redo());
        EXPECT_EQ(stack.size(), 2u);

        EXPECT_TRUE(stack.undo());
        EXPECT_EQ(value, 10);
        EXPECT_TRUE(stack.undo());
        EXPECT_EQ(value, 0);
        EXPECT_FALSE(stack.is_dirty());
    }

    TEST(undo_stack, group_commands_undo_in_reverse)
    {
        undo_stack stack;
        int value = 1;

        stack.begin_group("Double Add");
        stack.push_and_execute(allocate_unique<set_value_command>(value, 1, 2, "Step1"));
        stack.push_and_execute(allocate_unique<set_value_command>(value, 2, 5, "Step2"));
        stack.end_group();

        EXPECT_EQ(value, 5);
        EXPECT_EQ(stack.size(), 1u);
        EXPECT_EQ(stack.next_undo_description(), "Double Add");

        EXPECT_TRUE(stack.undo());
        EXPECT_EQ(value, 1);

        EXPECT_TRUE(stack.redo());
        EXPECT_EQ(value, 5);
    }

    TEST(undo_stack, merge_consecutive_commands)
    {
        undo_stack stack;
        int value = 0;

        stack.push_and_execute(allocate_unique<set_value_command>(value, 0, 1, "Drag"));
        stack.push_and_execute(allocate_unique<set_value_command>(value, 1, 2, "Drag"));
        stack.push_and_execute(allocate_unique<set_value_command>(value, 2, 3, "Drag"));

        EXPECT_EQ(value, 3);
        EXPECT_EQ(stack.size(), 1u);

        EXPECT_TRUE(stack.undo());
        EXPECT_EQ(value, 0);
    }

    TEST(undo_stack, max_commands_eviction_and_dirty_tracking)
    {
        undo_stack stack;
        stack.set_max_commands(2);
        int value = 0;

        stack.push_and_execute(allocate_unique<set_value_command>(value, 0, 1, "1"));
        stack.mark_saved();
        EXPECT_FALSE(stack.is_dirty());

        stack.push_and_execute(allocate_unique<set_value_command>(value, 1, 2, "2"));
        EXPECT_TRUE(stack.is_dirty());

        stack.push_and_execute(allocate_unique<set_value_command>(value, 2, 3, "3"));
        EXPECT_EQ(stack.size(), 2u);
        EXPECT_TRUE(stack.is_dirty());
    }
}
