#include <oblo/editor/windows/scene_hierarchy.hpp>

#include <oblo/core/array_size.hpp>
#include <oblo/core/deque.hpp>
#include <oblo/core/finally.hpp>
#include <oblo/core/iterator/reverse_range.hpp>
#include <oblo/ecs/entity_registry.hpp>
#include <oblo/ecs/range.hpp>
#include <oblo/editor/data/drag_and_drop_payload.hpp>
#include <oblo/editor/service_context.hpp>
#include <oblo/editor/services/editor_world.hpp>
#include <oblo/editor/services/scene_undo.hpp>
#include <oblo/editor/services/selected_entities.hpp>
#include <oblo/editor/services/shortcut_registry.hpp>
#include <oblo/editor/services/undo_stack.hpp>
#include <oblo/editor/ui/ui_shell.hpp>
#include <oblo/editor/utility/entity_utility.hpp>
#include <oblo/editor/window_update_context.hpp>
#include <oblo/math/quaternion.hpp>
#include <oblo/math/vec3.hpp>
#include <oblo/scene/components/children_component.hpp>
#include <oblo/scene/components/entity_hierarchy_component.hpp>
#include <oblo/scene/components/name_component.hpp>
#include <oblo/scene/components/parent_component.hpp>
#include <oblo/scene/utility/ecs_utility.hpp>

#include <cstring>

namespace oblo::editor
{
    scene_hierarchy::~scene_hierarchy() = default;

    void scene_hierarchy::init(const window_update_context& ctx)
    {
        m_editorWorld = ctx.services.find<editor_world>();
    }

    bool scene_hierarchy::update(const window_update_context& ctx)
    {
        bool open{true};
        auto* const shell = ctx.services.find<ui_shell>();
        if (!shell || !m_editorWorld)
        {
            return open;
        }

        if (shell->begin_panel("hierarchy"_hsv, "Hierarchy", &open, ui::dock_zone::left))
        {
            ui::context& u = shell->ui();

            auto* const entityRegistry = m_editorWorld->get_entity_registry();
            auto* const selection = m_editorWorld->get_selected_entities();
            auto* const undoStack = ctx.services.find<undo_stack>();
            auto* const undoCtx = ctx.services.find<scene_undo_context>();

            ecs::entity reparentChild{};
            ecs::entity reparentNewParent{};
            bool doReparent = false;

            const ui::layout_id ctxPopupId = u.make_id("hierarchy_ctx");
            if (shell->current_panel_rect().contains(u.mouse_position()) &&
                u.mouse_released_this_frame(mouse_key::right))
            {
                m_contextMenuPos = u.mouse_position();
                ui::open_popup(u, ctxPopupId);
            }

            const bool isRenaming = bool{m_renameEntity};

            auto startRename = [&]()
            {
                if (isRenaming)
                {
                    return;
                }

                const auto selectedEntities = selection->get();

                if (selectedEntities.size() != 1u)
                {
                    return;
                }

                const ecs::entity e = selectedEntities[0];
                m_renameEntity = e;

                cstring_view currentName;

                if (const auto* nameComponent = entityRegistry->try_get<name_component>(e))
                {
                    currentName = nameComponent->value;
                }

                m_renameLength = min(u32(currentName.size()), u32(array_size(m_renameBuffer) - 1u));
                std::memcpy(m_renameBuffer, currentName.data(), m_renameLength);
                m_renameBuffer[m_renameLength] = '\0';
                m_renameNeedsFocus = true;
            };

            const auto* const shortcutReg = ctx.services.find<shortcut_registry>();
            if (shortcutReg && shortcutReg->is_triggered(u, shortcuts::hierarchy_rename) &&
                !u.is_popup_open(ctxPopupId))
            {
                startRename();
            }

            if (shortcutReg && shortcutReg->is_triggered(u, shortcuts::hierarchy_delete) &&
                !u.is_popup_open(ctxPopupId) && !isRenaming)
            {
                const span selectedEntities = selection->get();
                if (!selectedEntities.empty())
                {
                    if (undoStack && undoCtx)
                    {
                        undoStack->push_and_execute<delete_entities_command>(
                            selectedEntities.size() == 1 ? "Delete Entity" : "Delete Entities",
                            *undoCtx,
                            selectedEntities);
                    }
                    else
                    {
                        for (const auto e : selectedEntities)
                        {
                            ecs_utility::destroy_hierarchy(*entityRegistry, e);
                        }
                        selection->clear();
                    }
                }
            }

            {
                constexpr f32 rowHeight = 22.f;
                constexpr f32 rowGap = 2.f;

                const ui::layout_id scrollId = u.make_id("hierarchy_scroll");
                auto scroll = ui::scroll_area(u,
                    scrollId,
                    {.gap = rowGap, .width = ui::percent_size(1.f), .height = ui::fill_size()});

                ecs::entity entityToSelect{};
                if (const auto eventId = selection->get_last_refresh_event_id(); m_lastRefreshEvent != eventId)
                {
                    const auto selectedEntities = selection->get();
                    if (selectedEntities.size() == 1)
                    {
                        entityToSelect = selectedEntities.front();
                    }
                    m_lastRefreshEvent = eventId;
                }

                if (entityToSelect != ecs::entity{})
                {
                    ecs::entity ancestor = entityToSelect;
                    while (const auto* pc = entityRegistry->try_get<parent_component>(ancestor))
                    {
                        ancestor = pc->parent;
                        if (!ancestor)
                        {
                            break;
                        }
                        u.push_id(u32(ancestor.value));
                        u.set_tree_open(u.make_id("entity"), true);
                        u.pop_id();
                    }
                }

                const auto rootsRange = entityRegistry->range<>().exclude<parent_component>();

                auto& stack = m_entityStack;
                m_visibleRows.clear();
                u32 scrollToRowIndex = ~0u;

                for (const auto& chunk : rootsRange)
                {
                    for (ecs::entity root : chunk.get<ecs::entity>())
                    {
                        stack.clear();
                        stack.push_back({.id = root, .depth = 0});

                        while (!stack.empty())
                        {
                            const auto info = stack.back();
                            stack.pop_back();

                            const ecs::entity e = info.id;
                            const children_component* cc = entityRegistry->try_get<children_component>(e);
                            const bool hasChildren = cc && !cc->children.empty();

                            if (e == entityToSelect)
                            {
                                scrollToRowIndex = m_visibleRows.size32();
                            }

                            m_visibleRows.push_back({.id = e, .depth = info.depth, .hasChildren = hasChildren});

                            if (hasChildren)
                            {
                                u.push_id(u32(e.value));
                                const bool isOpen = u.is_tree_open(u.make_id("entity"));
                                u.pop_id();

                                if (isOpen)
                                {
                                    const auto& children = cc->children;
                                    const u16 childDepth = u16(info.depth + 1u);
                                    for (u32 ci = children.size32(); ci > 0; --ci)
                                    {
                                        stack.push_back({.id = children[ci - 1], .depth = childDepth});
                                    }
                                }
                            }
                        }
                    }
                }

                if (scrollToRowIndex != ~0u)
                {
                    ui::scroll_to_item(u, scrollId, scrollToRowIndex, rowHeight, rowGap);
                }

                {
                    const ui::list_clipper clipper{u, scrollId, m_visibleRows.size32(), rowHeight, rowGap};

                    for (u32 rowIdx = clipper.display_start(); rowIdx < clipper.display_end(); ++rowIdx)
                    {
                        const auto& row = m_visibleRows[rowIdx];
                        const ecs::entity e = row.id;
                        const bool isSelected = selection->contains(e);

                        u.push_id(u32(e.value));
                        const ui::layout_id nodeId = u.make_id("entity");

                        const char* const name = entity_utility::get_name_cstr(*entityRegistry, e);

                        ui::tree_node(u,
                            nodeId,
                            hashed_string_view{name ? name : "Entity"},
                            {
                                .leaf = !row.hasChildren,
                                .selected = isSelected,
                                .noTreePush = true,
                                .indentDepth = row.depth,
                                .fixedHeight = rowHeight,
                            });

                        if (u.was_clicked(nodeId) && !isRenaming)
                        {
                            const bool ctrl = u.primary_mod_down();
                            if (!ctrl)
                            {
                                selection->clear();
                            }
                            selection->add(e);
                        }

                        if (m_renameEntity == e)
                        {
                            ui::rect rowRect{};

                            if (u.get_last_frame_rect(nodeId, rowRect))
                            {
                                const f32 textOffsetX = 20.f + f32(row.depth) * 16.f;
                                const ui::container_descriptor editDesc{
                                    .elementId = u.make_id("rename_edit"),
                                    .direction = ui::layout_direction::left_to_right,
                                    .width = ui::fixed_size(max(rowRect.width - textOffsetX, 100.f)),
                                    .height = ui::fit_size(),
                                    .backgroundColor = u.get_theme().popupBg,
                                    .cornerRadius = vec4::splat(3.f),
                                    .floating =
                                        ui::floating_config{
                                            .anchorId = nodeId,
                                            .anchorPoint = ui::alignment::center_left(),
                                            .selfPoint = ui::alignment::center_left(),
                                            .offset = {textOffsetX, 0.f},
                                            .ignoreParentClip = true,
                                        },
                                    .isFloating = true,
                                };

                                ui::begin_container(u.get_layout(), editDesc);

                                const ui::layout_id renameId = u.make_id("rename_input");
                                if (m_renameNeedsFocus)
                                {
                                    u.focus_text_input(renameId, true);
                                    m_renameNeedsFocus = false;
                                }

                                ui::text_input(u,
                                    renameId,
                                    m_renameBuffer,
                                    m_renameLength,
                                    u32(array_size(m_renameBuffer) - 1u),
                                    {},
                                    {.padding = {4.f, 4.f, 2.f, 2.f}, .width = ui::percent_size(1.f)});

                                ui::end_container(u.get_layout());

                                if (u.key_pressed_this_frame(keyboard_key::enter))
                                {
                                    auto* nameComponent = entityRegistry->try_get<name_component>(e);
                                    const bool hadName = nameComponent != nullptr;
                                    const string oldName = hadName ? nameComponent->value : string{};
                                    const string_view newName{m_renameBuffer, m_renameLength};

                                    if (undoStack && undoCtx)
                                    {
                                        if (!hadName || oldName != newName)
                                        {
                                            undoStack->push_and_execute<rename_entity_command>("Rename Entity",
                                                *undoCtx,
                                                e,
                                                oldName,
                                                newName,
                                                hadName);
                                        }
                                    }
                                    else
                                    {
                                        if (!nameComponent)
                                        {
                                            entityRegistry->add<name_component>(e);
                                            nameComponent = entityRegistry->try_get<name_component>(e);
                                        }

                                        if (nameComponent)
                                        {
                                            nameComponent->value = newName;
                                        }
                                    }

                                    m_renameEntity = {};
                                }
                                else if (!u.is_text_input_focused(renameId))
                                {
                                    m_renameEntity = {};
                                }
                            }
                            else
                            {
                                m_renameEntity = {};
                            }
                        }

                        if (u.begin_drag_drop_source(nodeId))
                        {
                            u.set_drag_drop_payload("OBLO_ENTITY"_hsv, as_bytes(span{&e, 1}));
                        }

                        if (u.begin_drag_drop_target(nodeId))
                        {
                            const auto payload = u.accept_drag_drop_payload("OBLO_ENTITY"_hsv);
                            if (payload.size() == sizeof(ecs::entity))
                            {
                                ecs::entity dropped{};
                                std::memcpy(&dropped, payload.data(), sizeof(ecs::entity));
                                if (dropped != e)
                                {
                                    reparentChild = dropped;
                                    reparentNewParent = e;
                                    doReparent = true;
                                }
                            }
                        }

                        u.pop_id();
                    }
                }

                if (ui::begin_popup(u, ctxPopupId, m_contextMenuPos))
                {
                    if (ui::menu_item(u, u.make_id("create_ent"), "Create Entity"_hsv))
                    {
                        const auto e = ecs_utility::create_named_physical_entity(*entityRegistry,
                            "New Entity",
                            {},
                            {},
                            quaternion::identity(),
                            vec3::splat(1));
                        if (undoStack && undoCtx)
                        {
                            undoStack->push_executed<create_entity_command>("Create Entity", *undoCtx, e);
                        }
                        selection->clear();
                        selection->add(e);
                        selection->push_refresh_event();
                        ui::close_popup(u, ctxPopupId);
                    }

                    const span selectedEntities = selection->get();
                    if (!selectedEntities.empty())
                    {
                        if (ui::menu_item(u, u.make_id("rename_ent"), "Rename Entity"_hsv, "F2"_hsv))
                        {
                            startRename();
                            ui::close_popup(u, ctxPopupId);
                        }

                        bool hasPrefabRoot = false;
                        for (const auto e : selectedEntities)
                        {
                            if (entityRegistry->has<entity_hierarchy_component>(e))
                            {
                                hasPrefabRoot = true;
                                break;
                            }
                        }

                        if (hasPrefabRoot &&
                            ui::menu_item(u,
                                u.make_id("expand_prefab"),
                                selectedEntities.size() == 1 ? "Expand Prefab"_hsv : "Expand Prefabs"_hsv))
                        {
                            for (const auto e : selectedEntities)
                            {
                                ecs_utility::detach_entity_hierarchy(*entityRegistry, e);
                            }
                            selection->push_refresh_event();
                            ui::close_popup(u, ctxPopupId);
                        }

                        if (ui::menu_item(u,
                                u.make_id("delete_ent"),
                                selectedEntities.size() == 1 ? "Delete Entity"_hsv : "Delete Entities"_hsv))
                        {
                            if (undoStack && undoCtx)
                            {
                                undoStack->push_and_execute<delete_entities_command>(
                                    selectedEntities.size() == 1 ? "Delete Entity" : "Delete Entities",
                                    *undoCtx,
                                    selectedEntities);
                            }
                            else
                            {
                                for (const auto e : selectedEntities)
                                {
                                    ecs_utility::destroy_hierarchy(*entityRegistry, e);
                                }
                                selection->clear();
                            }
                            ui::close_popup(u, ctxPopupId);
                        }
                    }

                    ui::end_popup(u);
                }
            }

            if (doReparent)
            {
                if (undoStack && undoCtx)
                {
                    ecs::entity oldParent{};
                    usize oldSiblingIndex{};
                    if (const auto* pc = entityRegistry->try_get<parent_component>(reparentChild))
                    {
                        oldParent = pc->parent;
                        if (const auto* cc = entityRegistry->try_get<children_component>(oldParent))
                        {
                            for (usize i = 0; i < cc->children.size(); ++i)
                            {
                                if (cc->children[i] == reparentChild)
                                {
                                    oldSiblingIndex = i;
                                    break;
                                }
                            }
                        }
                    }

                    if (oldParent != reparentNewParent)
                    {
                        undoStack->push_and_execute<reparent_entity_command>("Reparent Entity",
                            *undoCtx,
                            reparentChild,
                            oldParent,
                            oldSiblingIndex,
                            reparentNewParent);
                    }
                }
                else
                {
                    ecs_utility::reparent_entity(*entityRegistry, reparentChild, reparentNewParent);
                }
            }

            shell->end_panel();
        }

        if (!open)
        {
            shell->remove_panel("hierarchy"_hsv);
        }

        return open;
    }
}
