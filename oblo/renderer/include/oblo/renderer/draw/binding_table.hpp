#pragma once

#include <oblo/core/deque.hpp>
#include <oblo/core/handle.hpp>
#include <oblo/core/pair.hpp>
#include <oblo/core/string/hashed_string_view.hpp>
#include <oblo/gpu/enums.hpp>
#include <oblo/gpu/forward.hpp>
#include <oblo/renderer/graph/forward.hpp>
#include <oblo/renderer/graph/pins.hpp>

#include <initializer_list>
#include <oblo/core/span.hpp>

namespace oblo
{
    struct bindable_resource
    {
        gpu::bindable_resource_kind kind;

        union {
            pin::buffer buffer;
            pin::texture texture;
            pin::acceleration_structure accelerationStructure;
            h32<gpu::sampler> sampler;
        };
    };

    class binding_table
    {
    public:
        void bind(hashed_string_view name, pin::buffer r)
        {
            m_kv.emplace_back(name, bindable_resource{.kind = gpu::bindable_resource_kind::buffer, .buffer = r});
        }

        void bind(hashed_string_view name, pin::texture r)
        {
            m_kv.emplace_back(name, bindable_resource{.kind = gpu::bindable_resource_kind::image, .texture = r});
        }

        void bind(hashed_string_view name, pin::acceleration_structure r)
        {
            m_kv.emplace_back(name,
                bindable_resource{.kind = gpu::bindable_resource_kind::acceleration_structure,
                    .accelerationStructure = r});
        }

        void bind(hashed_string_view name, h32<gpu::sampler> s)
        {
            m_kv.emplace_back(name, bindable_resource{.kind = gpu::bindable_resource_kind::sampler, .sampler = s});
        }

        void bind_buffers(std::initializer_list<pair<hashed_string_view, pin::buffer>> list)
        {
            for (const auto& [k, v] : list)
            {
                bind(k, v);
            }
        }

        void bind_textures(std::initializer_list<pair<hashed_string_view, pin::texture>> list)
        {
            for (const auto& [k, v] : list)
            {
                bind(k, v);
            }
        }

        const bindable_resource* try_find(hashed_string_view name) const
        {
            for (const auto& [k, v] : m_kv)
            {
                if (k == name)
                {
                    return &v;
                }
            }

            return nullptr;
        }

        void remove(hashed_string_view name)
        {
            for (auto it = m_kv.begin(); it != m_kv.end(); ++it)
            {
                if (it->key == name)
                {
                    m_kv.erase_unordered(it);
                    return;
                }
            }
        }

        void clear()
        {
            m_kv.clear();
        }

    private:
        struct key_value
        {
            hashed_string_view key;
            bindable_resource value;
        };

    private:
        deque<key_value> m_kv;
    };

    class binding_tables_span
    {
    public:
        binding_tables_span() = default;
        binding_tables_span(const binding_tables_span&) = default;
        binding_tables_span(const binding_table& t) : m_table{&t}, m_count{1} {}

        binding_tables_span(span<const binding_table* const> tables) : m_array{tables.data()}, m_count{tables.size()}
        {
            if (m_count == 1)
            {
                m_table = m_array[0];
            }
        }

        template <usize N>
        binding_tables_span(const binding_table* (&array)[N]) : binding_tables_span{span{array}}
        {
        }

        span<const binding_table* const> as_span() const noexcept
        {
            auto* const array = m_count == 1 ? &m_table : m_array;
            return span<const binding_table* const>{array, m_count};
        }

    private:
        const binding_table* m_table{};
        const binding_table* const* m_array{};
        usize m_count{};
    };
}