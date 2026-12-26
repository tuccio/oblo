#pragma once

#include <oblo/core/buffered_array.hpp>
#include <oblo/core/subscribe/subscriber_list.hpp>

namespace oblo
{
    template <typename Tag, typename Callback>
    class subscriber_dispatcher : public subscriber_list<Tag, Callback>
    {
    public:
        using subscriber_list_type = subscriber_list<Tag, Callback>;

    public:
        void dispatch() noexcept;

        void shutdown() noexcept;

    private:
        using subscriber_list<Tag, Callback>::m_lock;
        using subscriber_list<Tag, Callback>::m_subscribers;
    };

    template <typename Tag, typename Callback>
    void subscriber_dispatcher<Tag, Callback>::dispatch() noexcept
    {
        OBLO_ASSERT(!m_lock);

        buffered_array<Callback, 16> snapshot;
        snapshot.reserve(m_subscribers.size());

        for (auto& subscriber : m_subscribers.values())
        {
            snapshot.push_back(subscriber.callback);
        }

        for (auto& callback : snapshot)
        {
            callback();
        }
    }

    template <typename Tag, typename Callback>
    void subscriber_dispatcher<Tag, Callback>::shutdown() noexcept
    {
        m_subscribers.clear();
    }
}