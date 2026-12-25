#include <oblo/editor/windows/command_palette_window.hpp>

#include <oblo/core/array_size.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/ecs/entity_registry.hpp>
#include <oblo/ecs/range.hpp>
#include <oblo/editor/service_context.hpp>
#include <oblo/editor/services/editor_world.hpp>
#include <oblo/editor/services/registered_commands.hpp>
#include <oblo/editor/services/scene_undo.hpp>
#include <oblo/editor/services/selected_entities.hpp>
#include <oblo/editor/services/undo_stack.hpp>
#include <oblo/editor/ui/ui_shell.hpp>
#include <oblo/editor/utility/entity_utility.hpp>
#include <oblo/editor/window_manager.hpp>
#include <oblo/editor/window_update_context.hpp>
#include <oblo/editor/windows/history_window.hpp>
#include <oblo/editor/windows/inspector.hpp>
#include <oblo/editor/windows/options_editor.hpp>
#include <oblo/editor/windows/scene_hierarchy.hpp>
#include <oblo/editor/windows/viewport.hpp>
#include <oblo/math/quaternion.hpp>
#include <oblo/math/vec3.hpp>
#include <oblo/scene/components/position_component.hpp>
#include <oblo/scene/utility/ecs_utility.hpp>

namespace oblo::editor
{
    namespace
    {
        viewport* find_viewport(const window_manager& wm, window_handle root)
        {
            const auto h = wm.find_child<viewport>(root, true);
            return wm.try_access<viewport>(h);
        }
    }

    command_palette_window::~command_palette_window() = default;

    void command_palette_window::init(const window_update_context& ctx)
    {
        m_commands = ctx.services.find<registered_commands>();
        m_editorWorld = ctx.services.find<editor_world>();
        OBLO_ASSERT(m_editorWorld);

        m_mode = palette_mode::commands;
        reset_filter();
    }

    void command_palette_window::reset_filter()
    {
        m_filterLen = 0;
        m_filterBuf[0] = '\0';
        m_selectedIndex = 0;
        m_focusSearch = true;
    }

    void command_palette_window::build_command_entries(const window_update_context& ctx)
    {
        m_entries.clear();
        string_builder sb;

        auto* const undoStack = ctx.services.find<undo_stack>();
        auto* const selection = m_editorWorld->get_selected_entities();
        const bool hasSelection = selection && !selection->get().empty();

        // Edit / History commands
        {
            const bool canUndo = undoStack && undoStack->can_undo();
            sb.clear().append("Edit: Undo");
            if (canUndo)
            {
                const string_view desc = undoStack->next_undo_description();
                if (!desc.empty())
                {
                    sb.append(" — ").append(desc);
                }
            }
            m_entries.push_back({
                .action = builtin_action::undo,
                .label = string{sb.view()},
                .shortcut = "Ctrl+Z",
                .enabled = canUndo,
            });
        }

        {
            const bool canRedo = undoStack && undoStack->can_redo();
            sb.clear().append("Edit: Redo");
            if (canRedo)
            {
                const string_view desc = undoStack->next_redo_description();
                if (!desc.empty())
                {
                    sb.append(" — ").append(desc);
                }
            }
            m_entries.push_back({
                .action = builtin_action::redo,
                .label = string{sb.view()},
                .shortcut = "Ctrl+Y",
                .enabled = canRedo,
            });
        }

        m_entries.push_back({
            .action = builtin_action::clear_history,
            .label = string{"Edit: Clear Undo History"},
            .enabled = undoStack && undoStack->size() > 0,
        });

        // Entity commands
        m_entries.push_back({
            .action = builtin_action::create_entity,
            .label = string{"Entity: Create Empty Entity"},
        });

        m_entries.push_back({
            .action = builtin_action::pick_select_entity,
            .label = string{"Entity: Select Entity..."},
        });

        m_entries.push_back({
            .action = builtin_action::pick_delete_entity,
            .label = string{"Entity: Delete Entity..."},
        });

        if (hasSelection)
        {
            const usize count = selection->get().size();
            sb.clear().format("Entity: Delete Selected ({})", count);
            m_entries.push_back({
                .action = builtin_action::delete_selected,
                .label = string{sb.view()},
                .shortcut = "Del",
            });
        }

        // Window commands
        m_entries.push_back({
            .action = builtin_action::open_viewport,
            .label = string{"Window: Open Viewport"},
        });
        m_entries.push_back({
            .action = builtin_action::open_hierarchy,
            .label = string{"Window: Open Hierarchy"},
        });
        m_entries.push_back({
            .action = builtin_action::open_inspector,
            .label = string{"Window: Open Inspector"},
        });
        m_entries.push_back({
            .action = builtin_action::open_history,
            .label = string{"Window: Open History"},
        });
        m_entries.push_back({
            .action = builtin_action::open_options,
            .label = string{"Window: Open Options"},
        });

        // Registered spawn commands
        if (m_commands)
        {
            u32 spawnIdx = 0;
            for (const auto& spawnCmd : m_commands->spawnEntityCommands)
            {
                sb.clear().append("Spawn: ").append(spawnCmd.name ? string_view{spawnCmd.name} : string_view{"Entity"});
                m_entries.push_back({
                    .action = builtin_action::spawn_registered,
                    .label = string{sb.view()},
                    .spawnIndex = spawnIdx,
                });
                ++spawnIdx;
            }
        }
    }

    void command_palette_window::build_entity_entries()
    {
        m_entityCandidates.clear();
        auto* const entities = m_editorWorld->get_entity_registry();
        if (!entities)
        {
            return;
        }

        for (const auto& chunk : entities->range<>())
        {
            for (const ecs::entity e : chunk.get<ecs::entity>())
            {
                m_entityCandidates.push_back(e);
            }
        }
    }

    bool command_palette_window::execute_command(const window_update_context& ctx, const palette_entry& entry)
    {
        if (!entry.enabled)
        {
            return true;
        }

        const window_handle parent = ctx.windowManager.get_parent(ctx.windowHandle);
        auto* const undoStack = ctx.services.find<undo_stack>();
        auto* const undoCtx = ctx.services.find<scene_undo_context>();
        auto* const entities = m_editorWorld->get_entity_registry();
        auto* const selection = m_editorWorld->get_selected_entities();

        switch (entry.action)
        {
        case builtin_action::undo:
            if (undoStack)
            {
                undoStack->undo();
            }
            return false;

        case builtin_action::redo:
            if (undoStack)
            {
                undoStack->redo();
            }
            return false;

        case builtin_action::clear_history:
            if (undoStack)
            {
                undoStack->clear();
            }
            return false;

        case builtin_action::create_entity:
            if (entities)
            {
                vec3 spawnPos{};
                if (auto* v = find_viewport(ctx.windowManager, parent))
                {
                    spawnPos = v->get_spawn_location();
                }

                const auto e = ecs_utility::create_named_physical_entity(*entities,
                    "New Entity",
                    {},
                    spawnPos,
                    quaternion::identity(),
                    vec3::splat(1));

                if (undoStack && undoCtx)
                {
                    undoStack->push_executed(allocate_unique<create_entity_command>(*undoCtx, e, "Create Entity"));
                }

                if (selection)
                {
                    selection->clear();
                    selection->add(e);
                    selection->push_refresh_event();
                }
            }
            return false;

        case builtin_action::delete_selected:
            if (entities && selection && !selection->get().empty())
            {
                const span selected = selection->get();
                if (undoStack && undoCtx)
                {
                    undoStack->push_and_execute(allocate_unique<delete_entities_command>(*undoCtx,
                        selected,
                        selected.size() == 1 ? "Delete Entity" : "Delete Entities"));
                }
                else
                {
                    for (const auto e : selected)
                    {
                        ecs_utility::destroy_hierarchy(*entities, e);
                    }
                    selection->clear();
                }
            }
            return false;

        case builtin_action::pick_select_entity:
            m_mode = palette_mode::pick_entity_select;
            reset_filter();
            return true;

        case builtin_action::pick_delete_entity:
            m_mode = palette_mode::pick_entity_delete;
            reset_filter();
            return true;

        case builtin_action::open_viewport:
            ctx.windowManager.create_child_window<viewport>(parent);
            return false;

        case builtin_action::open_hierarchy:
            ctx.windowManager.create_child_window<scene_hierarchy>(parent, window_flags::unique_sibling, {});
            return false;

        case builtin_action::open_inspector:
            ctx.windowManager.create_child_window<inspector>(parent, window_flags::unique_sibling, {});
            return false;

        case builtin_action::open_history:
            ctx.windowManager.create_child_window<history_window>(parent, window_flags::unique_sibling, {});
            return false;

        case builtin_action::open_options:
            ctx.windowManager.create_child_window<options_editor>(ctx.windowManager.get_parent(parent),
                window_flags::unique_sibling,
                {});
            return false;

        case builtin_action::spawn_registered:
            if (m_commands && entry.spawnIndex < m_commands->spawnEntityCommands.size() && entities)
            {
                auto& spawnCmd = m_commands->spawnEntityCommands[entry.spawnIndex];
                const auto e = spawnCmd.spawn(*entities);
                if (auto* const p = entities->try_get<position_component>(e))
                {
                    if (auto* v = find_viewport(ctx.windowManager, parent))
                    {
                        p->value = v->get_spawn_location();
                    }
                }

                if (undoStack && undoCtx)
                {
                    undoStack->push_executed(allocate_unique<create_entity_command>(*undoCtx,
                        e,
                        spawnCmd.name ? string_view{spawnCmd.name} : string_view{"Spawn Entity"}));
                }

                if (selection)
                {
                    selection->clear();
                    selection->add(e);
                    selection->push_refresh_event();
                }
            }
            return false;
        }

        return false;
    }

    bool command_palette_window::update(const window_update_context& ctx)
    {
        auto* const shell = ctx.services.find<ui_shell>();
        if (!shell)
        {
            return false;
        }

        bool isOpen{true};
        ui::context& u = shell->ui();

        if (u.key_pressed_this_frame(keyboard_key::escape))
        {
            if (m_mode != palette_mode::commands)
            {
                m_mode = palette_mode::commands;
                reset_filter();
                return true;
            }
            return false;
        }

        const f32 width = 760.f;
        const f32 height = 460.f;

        {
            const ui::container_descriptor modalDesc{
                .elementId = u.make_id("cmd_palette_modal"),
                .direction = ui::layout_direction::top_to_bottom,
                .width = ui::fixed_size(width),
                .height = ui::fixed_size(height),
                .backgroundColor = u.get_theme().popupBg,
                .cornerRadius = vec4::splat(6.f),
                .borderColor = u.get_theme().border,
                .borderWidth = 1.f,
                .floating =
                    {
                        .anchorPoint = ui::alignment::center(),
                        .selfPoint = ui::alignment::center(),
                        .layer = ui::draw_layer::modal,
                        .ignoreParentClip = true,
                        .anchorToViewport = true,
                    },
                .isFloating = true,
                .clipChildren = true,
            };
            ui::begin_container(u.get_layout(), modalDesc);

            {
                auto root = ui::panel(u,
                    u.make_id("palette_root"),
                    {
                        .backgroundColor = u.get_theme().popupBg,
                        .cornerRadius = 6.f,
                        .padding = {12.f, 12.f, 12.f, 12.f},
                        .direction = ui::layout_direction::top_to_bottom,
                        .gap = 8.f,
                        .width = ui::percent_size(1.f),
                        .height = ui::percent_size(1.f),
                    });

                const ui::layout_id searchId = u.make_id("search");
                if (m_focusSearch)
                {
                    u.focus_text_input(searchId);
                    m_focusSearch = false;
                }

                hashed_string_view placeholder = "Search commands..."_hsv;
                if (m_mode == palette_mode::pick_entity_select)
                {
                    placeholder = "Select entity... (Esc to go back)"_hsv;
                }
                else if (m_mode == palette_mode::pick_entity_delete)
                {
                    placeholder = "Delete entity... (Esc to go back)"_hsv;
                }

                ui::text_input(u,
                    searchId,
                    m_filterBuf,
                    m_filterLen,
                    u32(array_size(m_filterBuf) - 1),
                    placeholder);

                auto scroll = ui::scroll_area(u,
                    u.make_id("cmd_list"),
                    {.width = ui::percent_size(1.f), .height = ui::percent_size(1.f)});

                const string_view filterView{m_filterBuf, m_filterLen};

                auto handleListNavigation = [&](u32 matchCount) -> bool
                {
                    if (matchCount > 0)
                    {
                        const bool shift =
                            u.key_down(keyboard_key::left_shift) || u.key_down(keyboard_key::right_shift);
                        if (u.key_pressed_this_frame(keyboard_key::down) ||
                            (!shift && u.key_pressed_this_frame(keyboard_key::tab)))
                        {
                            m_selectedIndex = (m_selectedIndex + 1u) % matchCount;
                        }
                        else if (u.key_pressed_this_frame(keyboard_key::up) ||
                            (shift && u.key_pressed_this_frame(keyboard_key::tab)))
                        {
                            m_selectedIndex = (m_selectedIndex + matchCount - 1u) % matchCount;
                        }

                        if (m_selectedIndex >= matchCount)
                        {
                            m_selectedIndex = 0;
                        }
                    }

                    return u.key_pressed_this_frame(keyboard_key::enter);
                };

                if (m_mode == palette_mode::commands)
                {
                    build_command_entries(ctx);

                    u32 matchCount = 0;
                    for (const auto& entry : m_entries)
                    {
                        if (contains_icase(entry.label, filterView))
                        {
                            ++matchCount;
                        }
                    }

                    const bool activateSelected = handleListNavigation(matchCount);

                    u32 idx = 0;
                    u32 visibleIdx = 0;
                    for (const auto& entry : m_entries)
                    {
                        ++idx;
                        if (!contains_icase(entry.label, filterView))
                        {
                            continue;
                        }

                        const bool isSelected = (visibleIdx == m_selectedIndex);
                        if (!entry.enabled)
                        {
                            u.begin_disabled();
                        }

                        const bool clicked = ui::selectable(u,
                            u.make_id(idx),
                            hashed_string_view{entry.label.c_str()},
                            isSelected);

                        if (!entry.enabled)
                        {
                            u.end_disabled();
                        }

                        if (entry.enabled && (clicked || (isSelected && activateSelected)))
                        {
                            isOpen = execute_command(ctx, entry);
                            break;
                        }

                        ++visibleIdx;
                    }
                }
                else
                {
                    build_entity_entries();
                    auto* const entities = m_editorWorld->get_entity_registry();
                    auto* const selection = m_editorWorld->get_selected_entities();
                    auto* const undoStack = ctx.services.find<undo_stack>();
                    auto* const undoCtx = ctx.services.find<scene_undo_context>();

                    string_builder sb;
                    u32 matchCount = 0;
                    for (const ecs::entity e : m_entityCandidates)
                    {
                        const auto* name = entity_utility::get_name_cstr(*entities, e);
                        sb.clear().format("{}  [{}]", name ? name : "Entity", e.value);
                        if (contains_icase(sb.view(), filterView))
                        {
                            ++matchCount;
                        }
                    }

                    const bool activateSelected = handleListNavigation(matchCount);

                    u32 idx = 0;
                    u32 visibleIdx = 0;
                    for (const ecs::entity e : m_entityCandidates)
                    {
                        ++idx;
                        const auto* name = entity_utility::get_name_cstr(*entities, e);
                        sb.clear().format("{}  [{}]", name ? name : "Entity", e.value);
                        if (!contains_icase(sb.view(), filterView))
                        {
                            continue;
                        }

                        const bool isSelected = (visibleIdx == m_selectedIndex);
                        const bool clicked =
                            ui::selectable(u, u.make_id(idx), sb.as<hashed_string_view>(), isSelected);

                        if (clicked || (isSelected && activateSelected))
                        {
                            if (m_mode == palette_mode::pick_entity_select && selection)
                            {
                                selection->clear();
                                selection->add(e);
                                selection->push_refresh_event();
                            }
                            else if (m_mode == palette_mode::pick_entity_delete && entities)
                            {
                                if (undoStack && undoCtx)
                                {
                                    undoStack->push_and_execute(allocate_unique<delete_entities_command>(*undoCtx,
                                        span<const ecs::entity>{&e, 1},
                                        "Delete Entity"));
                                }
                                else
                                {
                                    ecs_utility::destroy_hierarchy(*entities, e);
                                    if (selection)
                                    {
                                        selection->remove(e);
                                    }
                                }
                            }

                            isOpen = false;
                            break;
                        }

                        ++visibleIdx;
                    }
                }
            }

            ui::end_container(u.get_layout());
        }

        return isOpen;
    }
}
