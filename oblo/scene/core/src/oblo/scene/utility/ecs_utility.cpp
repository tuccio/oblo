#include <oblo/scene/utility/ecs_utility.hpp>

#include <oblo/core/deque.hpp>
#include <oblo/ecs/component_type_desc.hpp>
#include <oblo/ecs/entity_registry.hpp>
#include <oblo/ecs/range.hpp>
#include <oblo/ecs/tag_type_desc.hpp>
#include <oblo/ecs/type_registry.hpp>
#include <oblo/log/log.hpp>
#include <oblo/math/transform.hpp>
#include <oblo/properties/property_registry.hpp>
#include <oblo/reflection/concepts/ranged_type_erasure.hpp>
#include <oblo/reflection/reflection_registry.hpp>
#include <oblo/scene/components/children_component.hpp>
#include <oblo/scene/components/entity_hierarchy_component.hpp>
#include <oblo/scene/components/entity_hierarchy_internal.hpp>
#include <oblo/scene/components/global_transform_component.hpp>
#include <oblo/scene/components/name_component.hpp>
#include <oblo/scene/components/parent_component.hpp>
#include <oblo/scene/components/position_component.hpp>
#include <oblo/scene/components/rotation_component.hpp>
#include <oblo/scene/components/scale_component.hpp>
#include <oblo/scene/components/tags.hpp>

namespace oblo::ecs
{
    struct component_type_tag;
    struct tag_type_tag;
}

namespace oblo::ecs_utility
{
    namespace
    {
        void register_reflected_component_types(const reflection::reflection_registry& reflection,
            ecs::type_registry* typeRegistry,
            property_registry* propertyRegistry,
            deque<reflection::type_handle>& componentTypes)
        {
            componentTypes.clear();
            reflection.find_by_tag<ecs::component_type_tag>(componentTypes);

            if (typeRegistry)
            {
                for (const auto typeHandle : componentTypes)
                {
                    const auto typeData = reflection.get_type_data(typeHandle);

                    if (typeRegistry->find_component(typeData.type))
                    {
                        continue;
                    }

                    const std::optional id = reflection.find_concept<uuid>(typeHandle);

                    if (!id)
                    {
                        log::error("Failed to register component {} because it's missing the uuid", typeData.type.name);
                        continue;
                    }

                    const std::optional rte = reflection.find_concept<reflection::ranged_type_erasure>(typeHandle);

                    if (!rte)
                    {
                        log::error("Failed to register component {} because it's the ranged_type_erasure concept",
                            typeData.type.name);
                        continue;
                    }

                    const ecs::component_type_desc desc{
                        .type = typeData.type,
                        .stableId = *id,
                        .size = typeData.size,
                        .alignment = typeData.alignment,
                        .create = rte->create,
                        .destroy = rte->destroy,
                        .move = rte->move,
                        .moveAssign = rte->moveAssign,
                    };

                    if (!typeRegistry->register_component(desc))
                    {
                        log::error("Failed to register component {}", typeData.type.name);
                    }
                }
            }

            if (propertyRegistry)
            {
                for (const auto typeHandle : componentTypes)
                {
                    const auto typeData = reflection.get_type_data(typeHandle);
                    propertyRegistry->build_from_reflection(typeData.type);
                }
            }
        }

        void register_reflected_tag_types(const reflection::reflection_registry& reflection,
            ecs::type_registry* typeRegistry,
            deque<reflection::type_handle>& tagTypes)
        {
            tagTypes.clear();
            reflection.find_by_tag<ecs::tag_type_tag>(tagTypes);

            if (typeRegistry)
            {
                for (const auto typeHandle : tagTypes)
                {
                    const auto typeData = reflection.get_type_data(typeHandle);

                    if (typeRegistry->find_tag(typeData.type))
                    {
                        continue;
                    }

                    const std::optional id = reflection.find_concept<uuid>(typeHandle);

                    if (!id)
                    {
                        log::error("Failed to register tag {} because it's missing the uuid", typeData.type.name);
                        continue;
                    }

                    const ecs::tag_type_desc desc{
                        .type = typeData.type,
                        .stableId = *id,
                    };

                    if (!typeRegistry->register_tag(desc))
                    {
                        log::error("Failed to register tag {}", typeData.type.name);
                    }
                }
            }
        }

        void attach_root_entity_to_parent(ecs::entity_registry& registry, ecs::entity e, ecs::entity parent)
        {
            {
                auto& entityParent = registry.add<parent_component>(e);
                OBLO_ASSERT(!entityParent.parent);

                entityParent.parent = parent;
            }

            {
                auto& parentChildren = registry.add<children_component>(parent);
                parentChildren.children.emplace_back(e);
            }
        }
    }

    void register_reflected_component_and_tag_types(const reflection::reflection_registry& reflection,
        ecs::type_registry* typeRegistry,
        property_registry* propertyRegistry)
    {
        deque<reflection::type_handle> types;

        register_reflected_component_types(reflection, typeRegistry, propertyRegistry, types);
        register_reflected_tag_types(reflection, typeRegistry, types);
    }

    ecs::entity create_named_physical_entity(ecs::entity_registry& registry,
        const ecs::component_and_tag_sets& extraComponentsOrTags,
        string_view name,
        ecs::entity parent,
        const vec3& position,
        const quaternion& rotation,
        const vec3& scale)
    {
        const auto& types = registry.get_type_registry();

        auto builtIn = ecs::make_type_sets<name_component,
            position_component,
            rotation_component,
            scale_component,
            global_transform_component>(types);

        if (parent)
        {
            builtIn.components.add(types.find_component<parent_component>());
        }

        auto typeSets = extraComponentsOrTags;
        typeSets.components.add(builtIn.components);

        const auto e = registry.create(typeSets);

        registry.get<name_component>(e).value = name;
        registry.get<position_component>(e).value = position;
        registry.get<rotation_component>(e).value = rotation;
        registry.get<scale_component>(e).value = scale;

        auto& transform = registry.get<global_transform_component>(e);
        transform.localToWorld = make_transform_matrix(position, rotation, scale);
        transform.lastFrameLocalToWorld = transform.localToWorld;

        if (parent)
        {
            attach_root_entity_to_parent(registry, e, parent);
        }

        return e;
    }

    void reparent_entity(ecs::entity_registry& registry, ecs::entity e, ecs::entity parent)
    {
        if (!parent)
        {
            auto* const entityParent = registry.try_get<parent_component>(e);

            if (entityParent && entityParent->parent)
            {
                // Already had a parent, detach it
                auto& parentChildren = registry.get<children_component>(entityParent->parent);

                parentChildren.children.erase(
                    std::remove(parentChildren.children.begin(), parentChildren.children.end(), e));
            }

            registry.remove<parent_component>(e);
        }
        else
        {
            auto& entityParent = registry.add<parent_component>(e);

            if (entityParent.parent)
            {
                // Already had a parent, detach it
                auto& parentChildren = registry.get<children_component>(entityParent.parent);

                parentChildren.children.erase(
                    std::remove(parentChildren.children.begin(), parentChildren.children.end(), e));
            }

            entityParent.parent = {};
            attach_root_entity_to_parent(registry, e, parent);
        }
    }

    ecs::entity find_parent(const ecs::entity_registry& registry, ecs::entity e)
    {
        auto* const pc = registry.try_get<parent_component>(e);
        return pc ? pc->parent : ecs::entity{};
    }

    void find_children(const ecs::entity_registry& registry, ecs::entity e, deque<ecs::entity>& outChildren)
    {
        auto* const cc = registry.try_get<children_component>(e);

        if (cc)
        {
            outChildren.append(cc->children.begin(), cc->children.end());
        }
    }

    OBLO_SCENE_API ecs::entity find_root(const ecs::entity_registry& registry, ecs::entity e)
    {
        auto current = e;

        for (auto* pc = registry.try_get<parent_component>(current); pc;)
        {
            current = pc->parent;
            pc = registry.try_get<parent_component>(current);
        }

        return current;
    }

    void find_roots(const ecs::entity_registry& registry, deque<ecs::entity>& outRoots)
    {
        const auto rootsRange = registry.range<>().exclude<parent_component>();

        for (const auto& chunk : rootsRange)
        {
            const auto entities = chunk.get<ecs::entity>();
            outRoots.append(entities.begin(), entities.end());
        }
    }

    namespace
    {
        void destroy_recursive(ecs::entity_registry& registry, ecs::entity e)
        {
            auto* const cc = registry.try_get<children_component>(e);

            if (cc)
            {
                for (auto child : cc->children)
                {
                    destroy_recursive(registry, child);
                }
            }

            registry.destroy(e);
        }
    }

    void destroy_hierarchy(ecs::entity_registry& registry, ecs::entity e)
    {
        reparent_entity(registry, e, {});
        destroy_recursive(registry, e);
    }

    bool detach_entity_hierarchy(ecs::entity_registry& registry, ecs::entity root)
    {
        if (!registry.has<entity_hierarchy_component>(root))
        {
            return false;
        }

        // Collect spawned descendants before mutating archetypes so we never invalidate chunk iterators.
        // Stop at nested prefab roots so they remain intact as independent prefab instances.
        deque<ecs::entity> queue;
        deque<ecs::entity> descendants;
        find_children(registry, root, queue);

        while (!queue.empty())
        {
            const ecs::entity current = queue.back();
            queue.pop_back();

            descendants.push_back(current);

            if (!registry.has<entity_hierarchy_component>(current))
            {
                find_children(registry, current, queue);
            }
        }

        registry.remove<entity_hierarchy_component>(root);

        if (registry.has<entity_hierarchy_loaded>(root))
        {
            registry.remove<entity_hierarchy_loaded>(root);
        }

        if (registry.has<entity_hierarchy_loading>(root))
        {
            registry.remove<entity_hierarchy_loading>(root);
        }

        for (const ecs::entity e : descendants)
        {
            if (registry.has<entity_hierarchy_instance_tag>(e))
            {
                registry.remove<entity_hierarchy_instance_tag>(e);
            }

            if (registry.has<transient_tag>(e))
            {
                registry.remove<transient_tag>(e);
            }
        }

        return true;
    }
}