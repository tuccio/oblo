#include <oblo/reflection/reflection_registry.hpp>

#include <oblo/ecs/range.hpp>
#include <oblo/ecs/utility/registration.hpp>
#include <oblo/reflection/reflection_registry_impl.hpp>
#include <oblo/reflection/registration/registrant.hpp>

namespace oblo::reflection
{
    reflection_registry::reflection_registry() : m_impl{allocate_unique<reflection_registry_impl>()}
    {
        m_impl->typesRegistry.register_component(ecs::make_component_type_desc<type_data>());
        m_impl->typesRegistry.register_component(ecs::make_component_type_desc<class_data>());
        m_impl->typesRegistry.register_component(ecs::make_component_type_desc<enum_data>());
        m_impl->typesRegistry.register_component(ecs::make_component_type_desc<array_data>());
        m_impl->typesRegistry.register_component(ecs::make_component_type_desc<function_data>());
        m_impl->typesRegistry.register_tag(ecs::make_tag_type_desc<fundamental_tag>());
    }

    reflection_registry::reflection_registry(reflection_registry&&) noexcept = default;

    reflection_registry& reflection_registry::operator=(reflection_registry&&) noexcept = default;

    reflection_registry::~reflection_registry() = default;

    reflection_registry::registrant reflection_registry::get_registrant()
    {
        return registrant{*this};
    }

    type_handle reflection_registry::find_type(const type_id& type) const
    {
        type_handle typeId{};

        const auto it = m_impl->typesMap.find(type);

        if (it != m_impl->typesMap.end())
        {
            const auto e = it->second;
            typeId = type_handle{e.value};
        }

        return typeId;
    }

    function_handle reflection_registry::find_function(hashed_string_view function) const
    {
        function_handle handle{};

        const auto it = m_impl->functionsMap.find(function);

        if (it != m_impl->functionsMap.end())
        {
            const auto e = it->second;
            handle = function_handle{e.value};
        }

        return handle;
    }

    class_handle reflection_registry::find_class(const type_id& type) const
    {
        class_handle classId{};

        const auto it = m_impl->typesMap.find(type);

        if (it != m_impl->typesMap.end())
        {
            const auto e = it->second;

            if (m_impl->registry.has<class_data>(e))
            {
                classId = class_handle{e.value};
            }
        }

        return classId;
    }

    enum_handle reflection_registry::find_enum(const type_id& type) const
    {
        enum_handle enumId{};

        const auto it = m_impl->typesMap.find(type);

        if (it != m_impl->typesMap.end())
        {
            const auto e = it->second;

            if (m_impl->registry.has<enum_data>(e))
            {
                enumId = enum_handle{e.value};
            }
        }

        return enumId;
    }

    type_data reflection_registry::get_type_data(type_handle typeId) const
    {
        const ecs::entity e{typeId.value};
        return m_impl->registry.get<type_data>(e);
    }

    class_handle reflection_registry::try_get_class(type_handle typeId) const
    {
        const ecs::entity e{typeId.value};
        return e && m_impl->registry.try_get<class_data>(e) != nullptr ? class_handle{e.value} : class_handle{};
    }

    enum_handle reflection_registry::try_get_enum(type_handle typeId) const
    {
        const ecs::entity e{typeId.value};
        return e && m_impl->registry.try_get<enum_data>(e) != nullptr ? enum_handle{e.value} : enum_handle{};
    }

    span<const field_data> reflection_registry::get_fields(class_handle classId) const
    {
        const auto e = ecs::entity{classId.value};
        return m_impl->registry.get<class_data>(e).fields;
    }

    span<const function_handle> reflection_registry::get_functions(class_handle classId) const
    {
        const auto e = ecs::entity{classId.value};
        return m_impl->registry.get<class_data>(e).functions;
    }

    function_data reflection_registry::get_function_data(function_handle functionId) const
    {
        const auto e = ecs::entity{functionId.value};
        return m_impl->registry.get<function_data>(e);
    }

    span<const cstring_view> reflection_registry::get_enumerator_names(enum_handle enumId) const
    {
        const auto e = ecs::entity{enumId.value};
        return m_impl->registry.get<enum_data>(e).names;
    }

    span<const byte> reflection_registry::get_enumerator_values(enum_handle enumId) const
    {
        const auto e = ecs::entity{enumId.value};
        return m_impl->registry.get<enum_data>(e).values;
    }

    type_id reflection_registry::get_underlying_type(enum_handle enumId) const
    {
        const auto e = ecs::entity{enumId.value};
        return m_impl->registry.get<enum_data>(e).underlyingType;
    }

    template <typename T>
    bool reflection_registry::has_tag(const type_id& tag, T handle) const
    {
        const auto tagType = m_impl->typesRegistry.find_tag(tag);

        if (!tagType)
        {
            return false;
        }

        const auto e = ecs::entity{handle.value};
        return m_impl->registry.get_component_and_tag_sets(e).tags.contains(tagType);
    }

    namespace
    {
        template <typename T>
        struct range_filter;

        template <>
        struct range_filter<type_handle>
        {
            using type = type_data;
        };

        template <>
        struct range_filter<function_handle>
        {
            using type = function_data;
        };

        template <typename T>
        using range_filter_t = typename range_filter<T>::type;
    }

    template <typename T>
    void reflection_registry::find_by_tag(const type_id& tag, deque<T>& handles) const
    {
        const auto tagType = m_impl->typesRegistry.find_tag(tag);

        if (!tagType)
        {
            return;
        }

        ecs::component_and_tag_sets sets{};
        sets.tags.add(tagType);

        for (auto&& chunk : m_impl->registry.range<range_filter_t<T>>().with(sets))
        {
            for (const auto e : chunk.template get<ecs::entity>())
            {
                handles.emplace_back(e.value);
            }
        }
    }

    template <typename T>
    void reflection_registry::find_by_concept(const type_id& type, deque<T>& handles) const
    {
        const auto componentType = m_impl->typesRegistry.find_component(type);

        if (!componentType)
        {
            return;
        }

        ecs::component_and_tag_sets sets{};
        sets.components.add(componentType);

        for (auto&& chunk : m_impl->registry.range<range_filter_t<T>>().with(sets))
        {
            for (const auto e : chunk.template get<ecs::entity>())
            {
                handles.emplace_back(e.value);
            }
        }
    }

    const void* reflection_registry::find_concept(type_handle typeId, const type_id& type) const
    {
        const auto e = ecs::entity{typeId.value};
        const auto c = m_impl->typesRegistry.find_component(type);

        return c ? m_impl->registry.try_get(e, c) : nullptr;
    }

    bool reflection_registry::is_fundamental(type_handle typeId) const
    {
        return m_impl->registry.has<fundamental_tag>(ecs::entity{typeId.value});
    }

    template bool reflection_registry::has_tag<type_handle>(const type_id&, type_handle) const;
    template bool reflection_registry::has_tag<function_handle>(const type_id&, function_handle) const;

    template void reflection_registry::find_by_tag<type_handle>(const type_id&, deque<type_handle>&) const;
    template void reflection_registry::find_by_tag<function_handle>(const type_id&, deque<function_handle>&) const;

    template void reflection_registry::find_by_concept<type_handle>(const type_id&, deque<type_handle>&) const;
    template void reflection_registry::find_by_concept<function_handle>(const type_id&, deque<function_handle>&) const;
}
