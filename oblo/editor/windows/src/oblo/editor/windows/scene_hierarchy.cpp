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
#include <oblo/editor/services/selected_entities.hpp>
#include <oblo/editor/utility/entity_utility.hpp>
#include <oblo/editor/window_update_context.hpp>
#include <oblo/math/quaternion.hpp>
#include <oblo/math/vec3.hpp>
#include <oblo/renderer/graph/frame_graph.hpp>
#include <oblo/scene/components/children_component.hpp>
#include <oblo/scene/components/name_component.hpp>
#include <oblo/scene/components/parent_component.hpp>
#include <oblo/scene/utility/ecs_utility.hpp>

#include <cstring>

#include <imgui.h>

namespace oblo::editor
{
    scene_hierarchy::~scene_hierarchy()
    {
        if (m_frameGraph)
        {
            m_uiHost.shutdown(*m_frameGraph);
        }
    }

    void scene_hierarchy::init(const window_update_context& ctx)
    {
        m_editorWorld = ctx.services.find<editor_world>();
        m_frameGraph = ctx.services.find<frame_graph>();
        if (m_frameGraph)
        {
            m_uiHost.init(*m_frameGraph);
        }
    }

    bool scene_hierarchy::update(const window_update_context&)
    {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{});
        bool open{true};

        if (ImGui::Begin("Hierarchy", &open, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse))
        {
            if (m_frameGraph && m_editorWorld && m_uiHost.begin_frame(ImGui::GetIO().DeltaTime))
            {
                ui::context& u = m_uiHost.ui();

                auto* const entityRegistry = m_editorWorld->get_entity_registry();
                auto* const selection = m_editorWorld->get_selected_entities();

                ecs::entity reparentChild{};
                ecs::entity reparentNewParent{};
                bool doReparent = false;

                const ui::layout_id ctxPopupId = u.make_id("hierarchy_ctx");
                if (u.mouse_released_this_frame(mouse_key::right))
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
                    m_renameInputState = {.cursor = m_renameLength,
                        .blinkTimer = 0.f,
                        .focused = true,
                        .selectAll = true};
                };

                if (u.key_pressed_this_frame(keyboard_key::f2) && !u.is_popup_open(ctxPopupId))
                {
                    startRename();
                }

                if (u.key_pressed_this_frame(keyboard_key::del) && !u.is_popup_open(ctxPopupId) && !isRenaming)
                {
                    for (const auto e : selection->get())
                    {
                        ecs_utility::destroy_hierarchy(*entityRegistry, e);
                    }
                    selection->clear();
                }

                {
                    const ui::layout_id scrollId = u.make_id("hierarchy_scroll");
                    auto scroll =
                        ui::scroll_area(u, scrollId, {.width = ui::percent_size(1.f), .height = ui::percent_size(1.f)});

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

                    const auto rootsRange = entityRegistry->range<>().exclude<parent_component>();

                    struct entity_stack_entry
                    {
                        ecs::entity id;
                        u32 ancestorsToPop;
                        bool forceExpand;
                    };

                    deque<entity_stack_entry> stack;

                    for (const auto& chunk : rootsRange)
                    {
                        for (ecs::entity root : chunk.get<ecs::entity>())
                        {
                            const bool isSelectedInTree = entityToSelect != ecs::entity{} &&
                                ecs_utility::find_root(*entityRegistry, entityToSelect) == root;

                            stack.assign(1, {.id = root, .ancestorsToPop = 0, .forceExpand = isSelectedInTree});

                            while (!stack.empty())
                            {
                                const auto info = stack.back();
                                stack.pop_back();

                                const ecs::entity e = info.id;
                                const children_component* cc = entityRegistry->try_get<children_component>(e);
                                const bool hasChildren = cc && !cc->children.empty();
                                const bool isSelected = selection->contains(e);

                                u.push_id(u32(e.value));
                                const ui::layout_id nodeId = u.make_id("entity");

                                if (info.forceExpand && hasChildren)
                                {
                                    u.set_tree_open(nodeId, true);
                                }

                                const char* const name = entity_utility::get_name_cstr(*entityRegistry, e);

                                const bool expanded = ui::tree_node(u,
                                    nodeId,
                                    hashed_string_view{name ? name : "Entity"},
                                    {.leaf = !hasChildren, .selected = isSelected});

                                if (u.was_clicked(nodeId) && !isRenaming)
                                {
                                    const bool ctrl =
                                        u.key_down(keyboard_key::left_ctrl) || u.key_down(keyboard_key::right_ctrl);
                                    if (!ctrl)
                                    {
                                        selection->clear();
                                    }
                                    selection->add(e);
                                }

                                if (m_renameEntity == e)
                                {
                                    // Floating inline edit box on top of the row being renamed.
                                    ui::rect rowRect{};

                                    if (u.get_last_frame_rect(nodeId, rowRect))
                                    {
                                        constexpr f32 textOffsetX = 20.f;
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
                                                    .zIndex = 150.f,
                                                    .ignoreParentClip = true,
                                                },
                                            .isFloating = true,
                                        };

                                        ui::begin_container(u.get_layout(), editDesc);

                                        ui::text_input(u,
                                            u.make_id("rename_input"),
                                            m_renameBuffer,
                                            m_renameLength,
                                            u32(array_size(m_renameBuffer) - 1u),
                                            m_renameInputState,
                                            {},
                                            {.padding = {4.f, 4.f, 2.f, 2.f}, .width = ui::percent_size(1.f)});

                                        ui::end_container(u.get_layout());

                                        if (u.key_pressed_this_frame(keyboard_key::enter))
                                        {
                                            auto* nameComponent = entityRegistry->try_get<name_component>(e);

                                            if (!nameComponent)
                                            {
                                                entityRegistry->add<name_component>(e);
                                                nameComponent = entityRegistry->try_get<name_component>(e);
                                            }

                                            if (nameComponent)
                                            {
                                                nameComponent->value = string_view{m_renameBuffer, m_renameLength};
                                            }

                                            m_renameEntity = {};
                                        }
                                        else if (!m_renameInputState.focused)
                                        {
                                            // Escape or click-outside cancels the rename.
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

                                if (expanded && hasChildren)
                                {
                                    const auto& children = cc->children;
                                    for (u32 ci = children.size32(); ci > 0; --ci)
                                    {
                                        stack.push_back({
                                            .id = children[ci - 1],
                                            .ancestorsToPop =
                                                (ci == children.size32()) ? (info.ancestorsToPop + 1u) : 0u,
                                            .forceExpand = info.forceExpand,
                                        });
                                    }
                                }
                                else
                                {
                                    for (u32 pop = 0; pop < info.ancestorsToPop; ++pop)
                                    {
                                        ui::tree_pop(u);
                                    }
                                }
                            }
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

                            if (ui::menu_item(u,
                                    u.make_id("delete_ent"),
                                    selectedEntities.size() == 1 ? "Delete Entity"_hsv : "Delete Entities"_hsv))
                            {
                                for (const auto e : selectedEntities)
                                {
                                    ecs_utility::destroy_hierarchy(*entityRegistry, e);
                                }
                                selection->clear();
                                ui::close_popup(u, ctxPopupId);
                            }
                        }

                        ui::end_popup(u);
                    }
                }

                if (doReparent)
                {
                    ecs_utility::reparent_entity(*entityRegistry, reparentChild, reparentNewParent);
                }

                m_uiHost.end_frame(*m_frameGraph);
            }
        }

        ImGui::End();
        ImGui::PopStyleVar();

        return open;
    }
}
