#pragma once

#include <bit>
#include <cstring>

#include <oblo/core/concepts/contiguous_container.hpp>
#include <oblo/core/debug.hpp>
#include <oblo/core/iterator/reverse_iterator.hpp>
#include <oblo/core/platform/compiler.hpp>
#include <oblo/core/types.hpp>
#include <oblo/core/utility.hpp>

namespace oblo
{
    class string_view
    {
    public:
        using value_type = char;
        using pointer = char*;
        using const_pointer = const char*;
        using reference = char&;
        using const_reference = const char&;
        using const_iterator = const char*;
        using iterator = const_iterator;
        using const_reverse_iterator = reverse_iterator<const_iterator>;
        using reverse_iterator = const_reverse_iterator;
        using size_type = usize;
        using difference_type = ptrdiff;

        static constexpr size_type npos = ~size_type{};

    public:
        constexpr string_view() = default;
        constexpr string_view(const string_view&) = default;
        constexpr string_view(string_view&&) noexcept = default;

        OBLO_FORCEINLINE constexpr string_view(const char* str, size_type count) : m_begin{str}, m_size{count} {}

        OBLO_FORCEINLINE constexpr string_view(const char8_t* str, size_type count) :
            m_begin{std::bit_cast<const_pointer>(str)}, m_size{count}
        {
        }

        OBLO_FORCEINLINE constexpr string_view(const char* b, const char* e) : m_begin{b}, m_size{usize(e - b)}
        {
            OBLO_ASSERT(b <= e);
        }

        OBLO_FORCEINLINE constexpr string_view(const char8_t* b, const char8_t* e) :
            m_begin{std::bit_cast<const_pointer>(b)}, m_size{usize(e - b)}
        {
            OBLO_ASSERT(b <= e);
        }

        OBLO_FORCEINLINE constexpr string_view(const char* str) : m_begin{str}, m_size{cstring_length(str)} {}
        OBLO_FORCEINLINE constexpr string_view(const char8_t* str) : string_view{std::bit_cast<const_pointer>(str)} {}

        template <contiguous_container_of<char> C>
        OBLO_FORCEINLINE constexpr string_view(const C& c) : m_begin{c.data()}, m_size{c.size()}
        {
        }

        OBLO_FORCEINLINE
        constexpr string_view& operator=(const string_view&) = default;
        constexpr string_view& operator=(string_view&&) noexcept = default;

        OBLO_FORCEINLINE constexpr const_pointer data() const noexcept
        {
            return m_begin;
        }

        OBLO_FORCEINLINE const char8_t* u8data() const noexcept
        {
            return reinterpret_cast<const char8_t*>(m_begin);
        }

        OBLO_FORCEINLINE constexpr const_reference at(usize i) const noexcept
        {
            OBLO_ASSERT(i < m_size);
            return m_begin[i];
        }

        OBLO_FORCEINLINE constexpr const_reference operator[](usize i) const noexcept
        {
            OBLO_ASSERT(i < m_size);
            return m_begin[i];
        }

        OBLO_FORCEINLINE constexpr const_reference front() const noexcept
        {
            OBLO_ASSERT(m_size > 0);
            return m_begin[0];
        }

        OBLO_FORCEINLINE constexpr const_reference back() const noexcept
        {
            OBLO_ASSERT(m_size > 0);
            return m_begin[m_size - 1];
        }

        OBLO_FORCEINLINE constexpr usize size() const noexcept
        {
            return m_size;
        }

        OBLO_FORCEINLINE constexpr u32 size32() const noexcept
        {
            return narrow_cast<u32>(m_size);
        }

        OBLO_FORCEINLINE constexpr bool empty() const noexcept
        {
            return m_size == 0;
        }

        constexpr string_view substr(size_type pos, size_type count = npos) const noexcept
        {
            OBLO_ASSERT(pos <= m_size);
            return {m_begin + pos, clamp_offset(m_size, pos, count)};
        }

        constexpr void remove_prefix(usize n)
        {
            *this = substr(n);
        }

        constexpr void remove_suffix(usize n)
        {
            *this = substr(0, m_size - n);
        }

        constexpr void swap(string_view& other)
        {
            const auto tmp = *this;
            *this = other;
            other = tmp;
        }

        OBLO_FORCEINLINE constexpr bool starts_with(string_view str) const
        {
            return str.size() <= size() && substr(0, str.size()) == str;
        }

        OBLO_FORCEINLINE constexpr bool ends_with(string_view str) const
        {
            return str.empty() || str.size() <= size() && substr(size() - str.size(), str.size()) == str;
        }

        constexpr size_type copy(pointer dst, size_type count, size_type pos = 0) const noexcept
        {
            OBLO_ASSERT(pos <= m_size);

            const auto rcount = clamp_offset(m_size, pos, count);

            for (const_pointer b = m_begin, e = m_begin + rcount; b != e; ++b)
            {
                *dst = *b;
                ++dst;
            }

            return rcount;
        }

        int compare(string_view str) const noexcept
        {
            const auto rlen = m_size < str.m_size ? m_size : str.m_size;
            const auto r = std::memcmp(m_begin, str.m_begin, rlen);

            if (r < 0 || (r == 0 && m_size < str.m_size))
            {
                return -1;
            }
            else if (r > 0 || (r == 0 && m_size > str.m_size))
            {
                return 1;
            }
            else
            {
                return 0;
            }
        }

        OBLO_FORCEINLINE constexpr bool operator==(string_view str) const noexcept
        {
            if (m_size != str.m_size)
            {
                return false;
            }

            for (size_type i = 0; i < m_size; ++i)
            {
                if (m_begin[i] != str.m_begin[i])
                {
                    return false;
                }
            }

            return true;
        }

        constexpr size_type find(string_view v, size_type pos = 0) const noexcept
        {
            if (v.size() > m_size)
            {
                return npos;
            }

            const auto last = 1 + m_size - v.size();

            for (size_type i = pos; i < last; ++i)
            {
                if (const auto candidate = substr(i, v.size()); candidate == v)
                {
                    return i;
                }
            }

            return npos;
        }

        constexpr size_type find(value_type ch, size_type pos = 0) const noexcept
        {
            for (size_type i = pos; i < m_size; ++i)
            {
                if (at(i) == ch)
                {
                    return i;
                }
            }

            return npos;
        }

        constexpr size_type find_first_of(string_view set, size_type pos = 0) const noexcept
        {
            for (size_type i = pos; i < m_size; ++i)
            {
                if (set.find(at(i)) != npos)
                {
                    return i;
                }
            }

            return npos;
        }

        constexpr size_type find_first_of(value_type c, size_type pos = 0) const noexcept
        {
            return find_first_of(string_view{&c, 1}, pos);
        }

        constexpr size_type find_last_of(string_view set, size_type pos = 0) const noexcept
        {
            for (size_type i = pos; i < m_size; ++i)
            {
                const auto index = m_size - i - 1;

                if (set.find(at(index)) != npos)
                {
                    return index;
                }
            }

            return npos;
        }

        constexpr size_type find_last_of(value_type c, size_type pos = 0) const noexcept
        {
            return find_last_of(string_view{&c, 1}, pos);
        }

        OBLO_FORCEINLINE constexpr const_iterator begin() const
        {
            return m_begin;
        }

        OBLO_FORCEINLINE constexpr const_iterator end() const
        {
            return m_begin + m_size;
        }

        OBLO_FORCEINLINE constexpr const_iterator cbegin() const
        {
            return m_begin;
        }

        OBLO_FORCEINLINE constexpr const_iterator cend() const
        {
            return m_begin + m_size;
        }

        OBLO_FORCEINLINE constexpr const_reverse_iterator rbegin() const
        {
            return const_reverse_iterator{m_begin};
        }

        OBLO_FORCEINLINE constexpr const_reverse_iterator rend() const
        {
            return const_reverse_iterator{m_begin + m_size};
        }

        OBLO_FORCEINLINE constexpr const_reverse_iterator crbegin() const
        {
            return const_reverse_iterator{m_begin};
        }

        OBLO_FORCEINLINE constexpr const_reverse_iterator crend() const
        {
            return const_reverse_iterator{m_begin + m_size};
        }

        template <typename T>
        T as() const noexcept
        {
            return T{m_begin, m_size};
        }

    private:
        const char* m_begin{};
        size_type m_size{};
    };

    inline namespace string_literals
    {
        consteval string_view operator""_sv(const char* str, usize length)
        {
            return {str, length};
        }

        consteval string_view operator""_sv(const char8_t* str, usize length)
        {
            return {str, length};
        }
    }

    constexpr bool contains_icase(string_view haystack, string_view needle) noexcept
    {
        if (needle.empty())
        {
            return true;
        }
        if (needle.size() > haystack.size())
        {
            return false;
        }

        auto foldAscii = [](char c) noexcept -> char
        {
            return (c >= 'A' && c <= 'Z') ? char(c + ('a' - 'A')) : c;
        };

        for (usize i = 0; i + needle.size() <= haystack.size(); ++i)
        {
            bool match = true;
            for (usize j = 0; j < needle.size(); ++j)
            {
                if (foldAscii(haystack[i + j]) != foldAscii(needle[j]))
                {
                    match = false;
                    break;
                }
            }
            if (match)
            {
                return true;
            }
        }

        return false;
    }
}