#include <oblo/editor/services/scene_undo.hpp>

#include <oblo/core/debug.hpp>
#include <oblo/core/overload.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/ecs/entity_registry.hpp>
#include <oblo/ecs/type_registry.hpp>
#include <oblo/editor/services/selected_entities.hpp>
#include <oblo/graphics/components/mesh_internal.hpp>
#include <oblo/graphics/components/skin_component.hpp>
#include <oblo/properties/property_registry.hpp>
#include <oblo/properties/property_tree.hpp>
#include <oblo/properties/visit.hpp>
#include <oblo/scene/components/children_component.hpp>
#include <oblo/scene/components/name_component.hpp>
#include <oblo/scene/components/parent_component.hpp>
#include <oblo/scene/components/position_component.hpp>
#include <oblo/scene/components/rotation_component.hpp>
#include <oblo/scene/components/scale_component.hpp>
#include <oblo/scene/utility/ecs_utility.hpp>

#include <algorithm>
#include <cstring>
#include <new>

namespace oblo::editor
{
    namespace
    {
        usize find_sibling_index(const ecs::entity_registry& reg, ecs::entity parent, ecs::entity child)
        {
            if (!parent || !reg.contains(parent))
            {
                return 0;
            }

            if (const auto* cc = reg.try_get<children_component>(parent))
            {
                for (usize i = 0; i < cc->children.size(); ++i)
                {
                    if (cc->children[i] == child)
                    {
                        return i;
                    }
                }
            }

            return 0;
        }

        void detach_from_parent_children(ecs::entity_registry& reg, ecs::entity parent, ecs::entity child)
        {
            if (!parent || !reg.contains(parent))
            {
                return;
            }

            if (auto* cc = reg.try_get<children_component>(parent))
            {
                const auto it = std::remove(cc->children.begin(), cc->children.end(), child);
                cc->children.erase(it, cc->children.end());
            }
        }

        void attach_child_at_index(ecs::entity_registry& reg, ecs::entity parent, ecs::entity child, usize index)
        {
            if (!parent || !reg.contains(parent))
            {
                return;
            }

            auto& pc = reg.add<parent_component>(child);
            pc.parent = parent;

            auto& cc = reg.add<children_component>(parent);
            const usize clamped = min(index, cc.children.size());
            cc.children.insert(cc.children.begin() + clamped, child);
        }

        void remap_entity_fields_in_component(const property_tree& tree,
            byte* data,
            const unordered_map<ecs::entity, ecs::entity>& remap)
        {
            const type_id entityTypeId = get_type_id<ecs::entity>();
            byte* ptr = data;

            visit(tree,
                overload{
                    [&ptr, &entityTypeId, &remap](const property_node& node, const property_node_start)
                    {
                        ptr += node.offset;

                        if (node.type == entityTypeId)
                        {
                            auto* const field = reinterpret_cast<ecs::entity*>(ptr);
                            if (const auto it = remap.find(*field); it != remap.end())
                            {
                                *field = it->second;
                            }
                            return visit_result::sibling;
                        }

                        return visit_result::recurse;
                    },
                    [&ptr](const property_node& node, const property_node_finish) { ptr -= node.offset; },
                    [&ptr](const property_node& node, const property_array& array, auto&& visitElement)
                    {
                        byte* const parentPtr = ptr;
                        byte* const arrayPtr = parentPtr + node.offset;
                        const usize count = array.size(arrayPtr);

                        for (usize i = 0; i < count; ++i)
                        {
                            ptr = static_cast<byte*>(array.at(arrayPtr, i));
                            visitElement();
                        }

                        ptr = parentPtr;
                        return visit_result::sibling;
                    },
                    [](const property&) { return visit_result::recurse; },
                });
        }
    }

    // --- scene_undo_context ---

    void scene_undo_context::set_world(ecs::entity_registry* registry,
        selected_entities* selection,
        const property_registry* propertyRegistry)
    {
        m_registry = registry;
        m_selection = selection;
        m_propertyRegistry = propertyRegistry;
        m_entityRemap.clear();
    }

    void scene_undo_context::detach_world()
    {
        m_registry = nullptr;
        m_selection = nullptr;
        m_entityRemap.clear();
    }

    ecs::entity_registry* scene_undo_context::get_entity_registry() const
    {
        return m_registry;
    }

    selected_entities* scene_undo_context::get_selected_entities() const
    {
        return m_selection;
    }

    const property_registry* scene_undo_context::get_property_registry() const
    {
        return m_propertyRegistry;
    }

    ecs::entity scene_undo_context::resolve(ecs::entity logicalId) const
    {
        ecs::entity current = logicalId;
        for (u32 depth = 0; depth < 32; ++depth)
        {
            const auto it = m_entityRemap.find(current);
            if (it == m_entityRemap.end() || it->second == current)
            {
                break;
            }
            current = it->second;
        }
        return current;
    }

    void scene_undo_context::record_remap(ecs::entity logicalId, ecs::entity liveId)
    {
        if (logicalId && liveId && logicalId != liveId)
        {
            m_entityRemap.emplace(logicalId, liveId);
        }
    }

    void scene_undo_context::clear_remaps()
    {
        m_entityRemap.clear();
    }

    // --- saved_component ---

    saved_component::saved_component(saved_component&& other) noexcept :
        m_type{other.m_type}, m_desc{other.m_desc}, m_storage{other.m_storage}, m_hasValue{other.m_hasValue}
    {
        other.m_type = {};
        other.m_desc = {};
        other.m_storage = nullptr;
        other.m_hasValue = false;
    }

    saved_component::~saved_component()
    {
        reset();
    }

    saved_component& saved_component::operator=(saved_component&& other) noexcept
    {
        if (this != &other)
        {
            reset();
            m_type = other.m_type;
            m_desc = other.m_desc;
            m_storage = other.m_storage;
            m_hasValue = other.m_hasValue;
            other.m_type = {};
            other.m_desc = {};
            other.m_storage = nullptr;
            other.m_hasValue = false;
        }
        return *this;
    }

    void saved_component::allocate(const ecs::component_type_desc& desc)
    {
        reset();
        m_desc = desc;
        if (desc.size > 0)
        {
            const std::align_val_t align{max<u32>(desc.alignment, alignof(std::max_align_t))};
            m_storage = static_cast<byte*>(::operator new(desc.size, align));
        }
    }

    bool saved_component::capture_move(ecs::entity_registry& reg, ecs::entity e, ecs::component_type type)
    {
        byte* src = reg.try_get(e, type);
        if (!src)
        {
            return false;
        }

        const auto& desc = reg.get_type_registry().get_component_type_desc(type);
        allocate(desc);
        m_type = type;

        if (m_storage)
        {
            if (desc.move)
            {
                desc.move(m_storage, src, 1);
            }
            else if (desc.create && desc.moveAssign)
            {
                desc.create(m_storage, 1);
                desc.moveAssign(m_storage, src, 1);
            }
            else
            {
                OBLO_ASSERT(false);
                reset();
                return false;
            }
        }

        m_hasValue = true;
        return true;
    }

    bool saved_component::restore_move_assign(ecs::entity_registry& reg, ecs::entity e) const
    {
        if (!m_hasValue)
        {
            return false;
        }

        byte* dst = reg.try_get(e, m_type);
        if (!dst)
        {
            return false;
        }

        if (m_storage)
        {
            if (m_desc.moveAssign)
            {
                m_desc.moveAssign(dst, m_storage, 1);
            }
            else if (m_desc.destroy && m_desc.move)
            {
                m_desc.destroy(dst, 1);
                m_desc.move(dst, m_storage, 1);
                // Re-create a valid moved-from state in m_storage so ~saved_component() is safe.
                if (m_desc.create)
                {
                    m_desc.create(m_storage, 1);
                }
            }
            else
            {
                OBLO_ASSERT(false);
                return false;
            }
        }

        return true;
    }

    bool saved_component::swap_with(ecs::entity_registry& reg, ecs::entity e)
    {
        if (!m_hasValue)
        {
            return false;
        }

        byte* live = reg.try_get(e, m_type);
        if (!live)
        {
            return false;
        }

        if (m_storage)
        {
            constexpr u32 stackBufSize = 128;
            constexpr u32 stackBufAlign = alignof(std::max_align_t);
            alignas(std::max_align_t) byte stackBuf[stackBufSize];

            const bool useHeap = m_desc.size > stackBufSize || m_desc.alignment > stackBufAlign;
            const std::align_val_t align{max<u32>(m_desc.alignment, stackBufAlign)};
            byte* temp = useHeap ? static_cast<byte*>(::operator new(m_desc.size, align)) : stackBuf;

            OBLO_ASSERT(m_desc.move && m_desc.moveAssign && m_desc.destroy);
            m_desc.move(temp, live, 1);
            m_desc.moveAssign(live, m_storage, 1);
            m_desc.moveAssign(m_storage, temp, 1);
            m_desc.destroy(temp, 1);

            if (useHeap)
            {
                ::operator delete(temp, align);
            }
        }

        return true;
    }

    ecs::component_type saved_component::get_type() const
    {
        return m_type;
    }

    bool saved_component::has_value() const
    {
        return m_hasValue;
    }

    void saved_component::reset()
    {
        if (m_storage)
        {
            if (m_hasValue && m_desc.destroy)
            {
                m_desc.destroy(m_storage, 1);
            }
            const std::align_val_t align{max<u32>(m_desc.alignment, alignof(std::max_align_t))};
            ::operator delete(m_storage, align);
            m_storage = nullptr;
        }
        m_type = {};
        m_desc = {};
        m_hasValue = false;
    }

    // --- saved_entity_subtree ---

    void saved_entity_subtree::capture_and_destroy(scene_undo_context& ctx, ecs::entity liveRoot)
    {
        clear();

        auto* const reg = ctx.get_entity_registry();
        if (!reg || !liveRoot || !reg->contains(liveRoot))
        {
            return;
        }

        const auto& typeRegistry = reg->get_type_registry();
        const ecs::component_type parentCompType = typeRegistry.find_component<parent_component>();
        const ecs::component_type childrenCompType = typeRegistry.find_component<children_component>();

        if (const auto* pc = reg->try_get<parent_component>(liveRoot))
        {
            m_rootParentLogicalId = pc->parent;
            m_rootSiblingIndex = find_sibling_index(*reg, pc->parent, liveRoot);
            detach_from_parent_children(*reg, pc->parent, liveRoot);
        }

        // Collect subtree in DFS order (parent before children).
        struct stack_entry
        {
            ecs::entity entity;
            ecs::entity parent;
        };

        dynamic_array<stack_entry> stack;
        stack.push_back({.entity = liveRoot, .parent = m_rootParentLogicalId});

        while (!stack.empty())
        {
            const auto entry = stack.back();
            stack.pop_back();

            if (!entry.entity || !reg->contains(entry.entity))
            {
                continue;
            }

            saved_entity saved{};
            saved.logicalId = entry.entity;
            saved.parentLogicalId = entry.parent;
            saved.types = reg->get_component_and_tag_sets(entry.entity);

            // Strip hierarchy components — rebuilt explicitly in restore().
            saved.types.components.remove(parentCompType);
            saved.types.components.remove(childrenCompType);

            for (const ecs::component_type type : reg->get_component_types(entry.entity))
            {
                if (type == parentCompType || type == childrenCompType)
                {
                    continue;
                }

                saved_component comp;
                if (comp.capture_move(*reg, entry.entity, type))
                {
                    saved.components.push_back(std::move(comp));
                }
            }

            if (const auto* cc = reg->try_get<children_component>(entry.entity))
            {
                // Push in reverse order so popping visits children in original order.
                for (usize i = cc->children.size(); i > 0; --i)
                {
                    stack.push_back({.entity = cc->children[i - 1], .parent = entry.entity});
                }
            }

            m_entities.push_back(std::move(saved));
        }

        // Destroy bottom-up (children before parent).
        for (usize i = m_entities.size(); i > 0; --i)
        {
            const ecs::entity e = m_entities[i - 1].logicalId;
            if (reg->contains(e))
            {
                reg->destroy(e);
            }

            if (auto* selection = ctx.get_selected_entities())
            {
                selection->remove(e);
            }
        }
    }

    ecs::entity saved_entity_subtree::restore(scene_undo_context& ctx)
    {
        auto* const reg = ctx.get_entity_registry();
        if (!reg || m_entities.empty())
        {
            return {};
        }

        const auto& typeRegistry = reg->get_type_registry();
        const auto* propertyRegistry = ctx.get_property_registry();

        unordered_map<ecs::entity, ecs::entity> localRemap;
        dynamic_array<ecs::entity> restoredLiveIds;
        restoredLiveIds.reserve(m_entities.size());

        // Pass 1: Recreate all entities and move-restore non-hierarchy components.
        for (auto& saved : m_entities)
        {
            const ecs::entity liveId = reg->create(saved.types);
            ctx.record_remap(saved.logicalId, liveId);
            localRemap.emplace(saved.logicalId, liveId);
            restoredLiveIds.push_back(liveId);

            for (auto& comp : saved.components)
            {
                comp.restore_move_assign(*reg, liveId);
            }
        }

        // Pass 2: Rebuild parent_component / children_component hierarchy.
        for (usize i = 0; i < m_entities.size(); ++i)
        {
            const auto& saved = m_entities[i];
            const ecs::entity liveChild = restoredLiveIds[i];

            if (i == 0)
            {
                if (m_rootParentLogicalId)
                {
                    const ecs::entity liveParent = ctx.resolve(m_rootParentLogicalId);
                    attach_child_at_index(*reg, liveParent, liveChild, m_rootSiblingIndex);
                }
            }
            else if (saved.parentLogicalId)
            {
                const ecs::entity liveParent = ctx.resolve(saved.parentLogicalId);
                if (liveParent && reg->contains(liveParent))
                {
                    auto& pc = reg->add<parent_component>(liveChild);
                    pc.parent = liveParent;

                    auto& cc = reg->add<children_component>(liveParent);
                    cc.children.push_back(liveChild);
                }
            }
        }

        // Pass 3: Remap any reflected ecs::entity fields inside restored components.
        if (propertyRegistry)
        {
            for (const ecs::entity liveId : restoredLiveIds)
            {
                for (const ecs::component_type type : reg->get_component_types(liveId))
                {
                    const auto& desc = typeRegistry.get_component_type_desc(type);
                    if (const auto* tree = propertyRegistry->try_get(desc.type))
                    {
                        if (byte* data = reg->try_get(liveId, type))
                        {
                            remap_entity_fields_in_component(*tree, data, localRemap);
                        }
                    }
                }
                reg->notify(liveId);
            }
        }
        else
        {
            for (const ecs::entity liveId : restoredLiveIds)
            {
                reg->notify(liveId);
            }
        }

        const ecs::entity rootLiveId = restoredLiveIds[0];
        m_entities.clear();
        return rootLiveId;
    }

    void saved_entity_subtree::clear()
    {
        m_entities.clear();
        m_rootParentLogicalId = {};
        m_rootSiblingIndex = 0;
    }

    bool saved_entity_subtree::empty() const
    {
        return m_entities.empty();
    }

    ecs::entity saved_entity_subtree::get_root_logical_id() const
    {
        return m_entities.empty() ? ecs::entity{} : m_entities[0].logicalId;
    }

    // --- transform_command ---

    transform_command::transform_command(scene_undo_context& ctx,
        ecs::entity entity,
        const trs& before,
        const trs& after,
        bool isJoint,
        u32 jointIndex,
        string_view description) :
        m_ctx{ctx},
        m_entity{entity},
        m_before{before},
        m_after{after},
        m_isJoint{isJoint},
        m_jointIndex{jointIndex},
        m_description{description}
    {
    }

    void transform_command::execute()
    {
        apply(m_after);
    }

    void transform_command::undo()
    {
        apply(m_before);
    }

    void transform_command::redo()
    {
        apply(m_after);
    }

    string_view transform_command::description() const
    {
        return m_description;
    }

    void transform_command::apply(const trs& value)
    {
        auto* const reg = m_ctx.get_entity_registry();
        if (!reg)
        {
            return;
        }

        const ecs::entity live = m_ctx.resolve(m_entity);
        if (!live || !reg->contains(live))
        {
            return;
        }

        if (m_isJoint)
        {
            if (auto* pose = reg->try_get<joint_pose_component>(live))
            {
                if (m_jointIndex < joint_pose_component::joints_per_chunk)
                {
                    pose->localPoses[m_jointIndex].translation = value.position;
                    pose->localPoses[m_jointIndex].rotation = value.rotation;
                    pose->localPoses[m_jointIndex].scale = value.scale;
                    reg->notify(live);
                }
            }
            return;
        }

        if (auto* pos = reg->try_get<position_component>(live))
        {
            pos->value = value.position;
        }
        if (auto* rot = reg->try_get<rotation_component>(live))
        {
            rot->value = value.rotation;
        }
        if (auto* scl = reg->try_get<scale_component>(live))
        {
            scl->value = value.scale;
        }

        reg->notify(live);
    }

    // --- create_entity_command ---

    create_entity_command::create_entity_command(scene_undo_context& ctx,
        ecs::entity createdEntity,
        string_view description) :
        m_ctx{ctx}, m_logicalId{createdEntity}, m_description{description}
    {
    }

    void create_entity_command::execute()
    {
        // Already created when pushed via push_executed; redo() handles recreation.
    }

    void create_entity_command::undo()
    {
        const ecs::entity live = m_ctx.resolve(m_logicalId);
        m_saved.capture_and_destroy(m_ctx, live);
    }

    void create_entity_command::redo()
    {
        const ecs::entity live = m_saved.restore(m_ctx);
        m_ctx.record_remap(m_logicalId, live);

        if (auto* selection = m_ctx.get_selected_entities(); selection && live)
        {
            selection->clear();
            selection->add(live);
            selection->push_refresh_event();
        }
    }

    string_view create_entity_command::description() const
    {
        return m_description;
    }

    // --- delete_entities_command ---

    delete_entities_command::delete_entities_command(scene_undo_context& ctx,
        span<const ecs::entity> liveEntities,
        string_view description) :
        m_ctx{ctx}, m_description{description}
    {
        m_logicalRoots.reserve(liveEntities.size());
        for (const ecs::entity e : liveEntities)
        {
            m_logicalRoots.push_back(e);
        }
    }

    void delete_entities_command::execute()
    {
        m_savedSubtrees.clear();
        m_savedSubtrees.reserve(m_logicalRoots.size());

        auto* const reg = m_ctx.get_entity_registry();
        if (!reg)
        {
            return;
        }

        for (const ecs::entity logicalRoot : m_logicalRoots)
        {
            const ecs::entity liveRoot = m_ctx.resolve(logicalRoot);
            if (!liveRoot || !reg->contains(liveRoot))
            {
                continue;
            }

            saved_entity_subtree subtree;
            subtree.capture_and_destroy(m_ctx, liveRoot);
            m_savedSubtrees.push_back(std::move(subtree));
        }

        if (auto* selection = m_ctx.get_selected_entities())
        {
            selection->clear();
        }
    }

    void delete_entities_command::undo()
    {
        // Restore in reverse order so sibling indices stay consistent.
        for (usize i = m_savedSubtrees.size(); i > 0; --i)
        {
            const ecs::entity liveRoot = m_savedSubtrees[i - 1].restore(m_ctx);
            if (auto* selection = m_ctx.get_selected_entities(); selection && liveRoot)
            {
                selection->add(liveRoot);
                selection->push_refresh_event();
            }
        }
        m_savedSubtrees.clear();
    }

    void delete_entities_command::redo()
    {
        execute();
    }

    string_view delete_entities_command::description() const
    {
        return m_description;
    }

    // --- rename_entity_command ---

    rename_entity_command::rename_entity_command(scene_undo_context& ctx,
        ecs::entity entity,
        string_view oldName,
        string_view newName,
        bool hadNameComponent) :
        m_ctx{ctx}, m_entity{entity}, m_oldName{oldName}, m_newName{newName}, m_hadNameComponent{hadNameComponent}
    {
    }

    void rename_entity_command::execute()
    {
        apply(m_newName, true);
    }

    void rename_entity_command::undo()
    {
        apply(m_oldName, m_hadNameComponent);
    }

    void rename_entity_command::redo()
    {
        apply(m_newName, true);
    }

    string_view rename_entity_command::description() const
    {
        return "Rename Entity";
    }

    void rename_entity_command::apply(string_view name, bool keepComponent)
    {
        auto* const reg = m_ctx.get_entity_registry();
        if (!reg)
        {
            return;
        }

        const ecs::entity live = m_ctx.resolve(m_entity);
        if (!live || !reg->contains(live))
        {
            return;
        }

        if (!keepComponent)
        {
            reg->remove<name_component>(live);
        }
        else
        {
            auto& nc = reg->add<name_component>(live);
            nc.value = name;
        }

        reg->notify(live);
    }

    // --- reparent_entity_command ---

    reparent_entity_command::reparent_entity_command(scene_undo_context& ctx,
        ecs::entity child,
        ecs::entity oldParent,
        usize oldSiblingIndex,
        ecs::entity newParent) :
        m_ctx{ctx},
        m_child{child},
        m_oldParent{oldParent},
        m_oldSiblingIndex{oldSiblingIndex},
        m_newParent{newParent}
    {
    }

    void reparent_entity_command::execute()
    {
        auto* const reg = m_ctx.get_entity_registry();
        if (!reg)
        {
            return;
        }

        const ecs::entity liveChild = m_ctx.resolve(m_child);
        const ecs::entity liveNewParent = m_newParent ? m_ctx.resolve(m_newParent) : ecs::entity{};
        if (!liveChild || !reg->contains(liveChild))
        {
            return;
        }

        ecs_utility::reparent_entity(*reg, liveChild, liveNewParent);
        reg->notify(liveChild);
    }

    void reparent_entity_command::undo()
    {
        auto* const reg = m_ctx.get_entity_registry();
        if (!reg)
        {
            return;
        }

        const ecs::entity liveChild = m_ctx.resolve(m_child);
        if (!liveChild || !reg->contains(liveChild))
        {
            return;
        }

        if (const auto* pc = reg->try_get<parent_component>(liveChild))
        {
            detach_from_parent_children(*reg, pc->parent, liveChild);
        }

        if (m_oldParent)
        {
            const ecs::entity liveOldParent = m_ctx.resolve(m_oldParent);
            attach_child_at_index(*reg, liveOldParent, liveChild, m_oldSiblingIndex);
        }
        else
        {
            reg->remove<parent_component>(liveChild);
        }

        reg->notify(liveChild);
    }

    void reparent_entity_command::redo()
    {
        execute();
    }

    string_view reparent_entity_command::description() const
    {
        return "Reparent Entity";
    }

    // --- add_component_command ---

    add_component_command::add_component_command(scene_undo_context& ctx,
        ecs::entity entity,
        ecs::component_type type,
        string_view componentName) :
        m_ctx{ctx}, m_entity{entity}, m_type{type}
    {
        string_builder sb;
        sb.format("Add {}", componentName);
        m_description = sb.view();
    }

    void add_component_command::execute()
    {
        // On initial push via push_executed, component was already added by component_factory.
    }

    void add_component_command::undo()
    {
        auto* const reg = m_ctx.get_entity_registry();
        if (!reg)
        {
            return;
        }

        const ecs::entity live = m_ctx.resolve(m_entity);
        if (!live || !reg->contains(live))
        {
            return;
        }

        if (m_saved.capture_move(*reg, live, m_type))
        {
            ecs::component_and_tag_sets types{};
            types.components.add(m_type);
            reg->remove(live, types);
            reg->notify(live);
        }
    }

    void add_component_command::redo()
    {
        auto* const reg = m_ctx.get_entity_registry();
        if (!reg)
        {
            return;
        }

        const ecs::entity live = m_ctx.resolve(m_entity);
        if (!live || !reg->contains(live))
        {
            return;
        }

        ecs::component_and_tag_sets types{};
        types.components.add(m_type);
        reg->add(live, types);
        m_saved.restore_move_assign(*reg, live);
        m_saved.reset();
        reg->notify(live);
    }

    string_view add_component_command::description() const
    {
        return m_description;
    }

    // --- remove_component_command ---

    remove_component_command::remove_component_command(scene_undo_context& ctx,
        ecs::entity entity,
        ecs::component_type type,
        string_view componentName) :
        m_ctx{ctx}, m_entity{entity}, m_type{type}
    {
        string_builder sb;
        sb.format("Remove {}", componentName);
        m_description = sb.view();
    }

    void remove_component_command::execute()
    {
        auto* const reg = m_ctx.get_entity_registry();
        if (!reg)
        {
            return;
        }

        const ecs::entity live = m_ctx.resolve(m_entity);
        if (!live || !reg->contains(live))
        {
            return;
        }

        if (m_saved.capture_move(*reg, live, m_type))
        {
            ecs::component_and_tag_sets types{};
            types.components.add(m_type);
            reg->remove(live, types);
            reg->notify(live);
        }
    }

    void remove_component_command::undo()
    {
        auto* const reg = m_ctx.get_entity_registry();
        if (!reg)
        {
            return;
        }

        const ecs::entity live = m_ctx.resolve(m_entity);
        if (!live || !reg->contains(live))
        {
            return;
        }

        ecs::component_and_tag_sets types{};
        types.components.add(m_type);
        reg->add(live, types);
        m_saved.restore_move_assign(*reg, live);
        m_saved.reset();
        reg->notify(live);
    }

    void remove_component_command::redo()
    {
        execute();
    }

    string_view remove_component_command::description() const
    {
        return m_description;
    }

    // --- reset_component_command ---

    reset_component_command::reset_component_command(scene_undo_context& ctx,
        ecs::entity entity,
        ecs::component_type type,
        string_view componentName) :
        m_ctx{ctx}, m_entity{entity}, m_type{type}
    {
        string_builder sb;
        sb.format("Reset {}", componentName);
        m_description = sb.view();
    }

    void reset_component_command::execute()
    {
        auto* const reg = m_ctx.get_entity_registry();
        if (!reg)
        {
            return;
        }

        const ecs::entity live = m_ctx.resolve(m_entity);
        if (!live || !reg->contains(live))
        {
            return;
        }

        if (m_otherState.capture_move(*reg, live, m_type))
        {
            byte* ptr = reg->try_get(live, m_type);
            const auto& desc = reg->get_type_registry().get_component_type_desc(m_type);
            desc.destroy(ptr, 1);
            desc.create(ptr, 1);
            reg->notify(live);
        }
    }

    void reset_component_command::undo()
    {
        auto* const reg = m_ctx.get_entity_registry();
        if (!reg)
        {
            return;
        }

        const ecs::entity live = m_ctx.resolve(m_entity);
        if (!live || !reg->contains(live))
        {
            return;
        }

        m_otherState.swap_with(*reg, live);
        reg->notify(live);
    }

    void reset_component_command::redo()
    {
        undo();
    }

    string_view reset_component_command::description() const
    {
        return m_description;
    }

    // --- property_edit_command ---

    property_edit_command::property_edit_command(scene_undo_context& ctx,
        ecs::entity entity,
        ecs::component_type componentType,
        usize byteOffset,
        value_data before,
        value_data after,
        string_view description) :
        m_ctx{ctx},
        m_entity{entity},
        m_componentType{componentType},
        m_byteOffset{byteOffset},
        m_before{std::move(before)},
        m_after{std::move(after)},
        m_description{description}
    {
    }

    void property_edit_command::execute()
    {
        apply(m_after);
    }

    void property_edit_command::undo()
    {
        apply(m_before);
    }

    void property_edit_command::redo()
    {
        apply(m_after);
    }

    string_view property_edit_command::description() const
    {
        return m_description;
    }

    void property_edit_command::apply(const value_data& data)
    {
        auto* const reg = m_ctx.get_entity_registry();
        if (!reg)
        {
            return;
        }

        const ecs::entity live = m_ctx.resolve(m_entity);
        if (!live || !reg->contains(live))
        {
            return;
        }

        byte* compPtr = reg->try_get(live, m_componentType);
        if (!compPtr)
        {
            return;
        }

        byte* fieldPtr = compPtr + m_byteOffset;

        switch (data.kind)
        {
        case value_kind::leaf:
            data.leaf.assign_to(data.propKind, fieldPtr);
            break;

        case value_kind::string_value: {
            property_value_wrapper w{string_view{data.str}};
            w.assign_to(data.propKind, fieldPtr);
            break;
        }

        case value_kind::vec3_value:
            *reinterpret_cast<vec3*>(fieldPtr) = data.v3;
            break;

        case value_kind::vec3u_value:
            *reinterpret_cast<vec3u*>(fieldPtr) = data.v3u;
            break;

        case value_kind::quaternion_value:
            *reinterpret_cast<quaternion*>(fieldPtr) = data.q;
            break;

        case value_kind::mat4_value:
            *reinterpret_cast<mat4*>(fieldPtr) = data.m4;
            break;

        case value_kind::raw_enum:
            if (data.enumSize > 0 && data.enumSize <= sizeof(u64))
            {
                std::memcpy(fieldPtr, &data.enumBytes, data.enumSize);
            }
            break;
        }

        reg->notify(live);
    }
}
