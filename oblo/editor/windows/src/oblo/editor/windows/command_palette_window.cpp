#include <oblo/editor/windows/command_palette_window.hpp>

#include <oblo/asset/asset_registry.hpp>
#include <oblo/core/array_size.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/ecs/entity_registry.hpp>
#include <oblo/ecs/range.hpp>
#include <oblo/editor/service_context.hpp>
#include <oblo/editor/services/asset_editor_manager.hpp>
#include <oblo/editor/services/editor_world.hpp>
#include <oblo/editor/services/registered_commands.hpp>
#include <oblo/editor/services/scene_undo.hpp>
#include <oblo/editor/services/selected_entities.hpp>
#include <oblo/editor/services/shortcut_registry.hpp>
#include <oblo/editor/services/undo_stack.hpp>
#include <oblo/editor/ui/ui_shell.hpp>
#include <oblo/editor/utility/entity_utility.hpp>
#include <oblo/editor/window_manager.hpp>
#include <oblo/editor/window_update_context.hpp>
#include <oblo/editor/windows/frame_capture_window.hpp>
#include <oblo/editor/windows/frame_graph_window.hpp>
#include <oblo/editor/windows/history_window.hpp>
#include <oblo/editor/windows/inspector.hpp>
#include <oblo/editor/windows/options_editor.hpp>
#include <oblo/editor/windows/scene_hierarchy.hpp>
#include <oblo/editor/windows/shortcuts_window.hpp>
#include <oblo/editor/windows/viewport.hpp>
#include <oblo/log/log.hpp>
#include <oblo/math/quaternion.hpp>
#include <oblo/math/vec3.hpp>
#include <oblo/scene/components/position_component.hpp>
#include <oblo/scene/utility/ecs_utility.hpp>

namespace oblo::editor
{
    namespace
    {
        constexpr uuid g_sceneAssetType = "9d257a82-a911-43c8-b8fb-1babd7117620"_uuid;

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
        m_assetEditorManager = ctx.services.find<asset_editor_manager>();
        m_assetRegistry = ctx.services.find<asset_registry>();

        m_mode = palette_mode::commands;
        reset_filter();
    }

    command_palette_window::active_scene_context command_palette_window::resolve_active_scene(
        const window_update_context& ctx) const
    {
        active_scene_context res{};

        if (m_assetEditorManager)
        {
            const uuid sceneAssetId = m_assetEditorManager->find_unique_asset_editor(g_sceneAssetType);
            if (!sceneAssetId.is_nil())
            {
                res.sceneWindow = m_assetEditorManager->get_asset_window(sceneAssetId);
                if (res.sceneWindow)
                {
                    if (auto* const services = ctx.windowManager.get_window_services(res.sceneWindow))
                    {
                        res.world = services->find<editor_world>();
                        res.undo = services->find<undo_stack>();
                        res.undoCtx = services->find<scene_undo_context>();
                    }
                }
            }
        }

        if (!res.world)
        {
            res.world = ctx.services.find<editor_world>();
            res.undo = ctx.services.find<undo_stack>();
            res.undoCtx = ctx.services.find<scene_undo_context>();
            if (res.world)
            {
                res.sceneWindow = ctx.windowManager.get_parent(ctx.windowHandle);
            }
        }

        return res;
    }

    void command_palette_window::reset_filter()
    {
        m_filterLen = 0;
        m_filterBuf[0] = '\0';
        m_selectedIndex = 0;
        m_focusSearch = true;
    }

    void command_palette_window::build_command_entries(const window_update_context& ctx,
        const active_scene_context& scene)
    {
        m_entries.clear();
        string_builder sb;
        const auto* const shortcutReg = ctx.services.find<shortcut_registry>();
        auto getShortcut = [shortcutReg](string_view id) -> string_view
        { return shortcutReg ? shortcutReg->get_display(id) : string_view{}; };

        // Global scene loading
        if (m_assetRegistry && m_assetEditorManager)
        {
            m_entries.push_back({
                .action = builtin_action::pick_open_scene,
                .label = string{"Scene: Open Scene..."},
            });
        }

        // Scene-scoped commands
        if (scene.world && scene.sceneWindow)
        {
            auto* const undoStack = scene.undo;
            auto* const selection = scene.world->get_selected_entities();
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
                    .shortcut = getShortcut(shortcuts::undo),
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
                    .shortcut = getShortcut(shortcuts::redo),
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
                m_entries.push_back({
                    .action = builtin_action::frame_selected,
                    .label = string{"Camera: Frame Selected"},
                    .shortcut = getShortcut(shortcuts::frame_selected),
                });

                const usize count = selection->get().size();
                sb.clear().format("Entity: Delete Selected ({})", count);
                m_entries.push_back({
                    .action = builtin_action::delete_selected,
                    .label = string{sb.view()},
                    .shortcut = getShortcut(shortcuts::hierarchy_delete),
                });
            }

            // Scene window commands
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

            // Registered spawn commands
            if (m_commands)
            {
                u32 spawnIdx = 0;
                for (const auto& spawnCmd : m_commands->spawnEntityCommands)
                {
                    sb.clear()
                        .append("Spawn: ")
                        .append(spawnCmd.name ? string_view{spawnCmd.name} : string_view{"Entity"});
                    m_entries.push_back({
                        .action = builtin_action::spawn_registered,
                        .label = string{sb.view()},
                        .spawnIndex = spawnIdx,
                    });
                    ++spawnIdx;
                }
            }
        }

        // Global window / dev commands
        m_entries.push_back({
            .action = builtin_action::open_options,
            .label = string{"Window: Open Options"},
        });
        m_entries.push_back({
            .action = builtin_action::open_shortcuts,
            .label = string{"Window: Open Shortcuts"},
        });
        m_entries.push_back({
            .action = builtin_action::open_frame_graph,
            .label = string{"Dev: Open Frame Graph"},
        });
        m_entries.push_back({
            .action = builtin_action::open_frame_capture,
            .label = string{"Dev: Open Frame Capture"},
        });
    }

    void command_palette_window::build_entity_entries(const active_scene_context& scene)
    {
        m_entityCandidates.clear();
        if (!scene.world)
        {
            return;
        }

        auto* const entities = scene.world->get_entity_registry();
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

    void command_palette_window::build_scene_entries()
    {
        m_sceneCandidates.clear();
        if (!m_assetRegistry)
        {
            return;
        }

        string_builder sb;
        m_assetRegistry->iterate_assets_by_type(g_sceneAssetType,
            [&](const uuid& assetId)
            {
                sb.clear();
                if (!m_assetRegistry->get_asset_name(assetId, sb))
                {
                    sb.append("Unnamed Scene");
                }
                m_sceneCandidates.push_back({.assetId = assetId, .name = string{sb.view()}});
                return true;
            });
    }

    bool command_palette_window::execute_command(const window_update_context& ctx,
        const active_scene_context& scene,
        const palette_entry& entry)
    {
        if (!entry.enabled)
        {
            return true;
        }

        auto* const shell = ctx.services.find<ui_shell>();
        const window_handle parent = ctx.windowManager.get_parent(ctx.windowHandle);
        const window_handle sceneWin = scene.sceneWindow;
        auto* const undoStack = scene.undo;
        auto* const undoCtx = scene.undoCtx;
        auto* const entities = scene.world ? scene.world->get_entity_registry() : nullptr;
        auto* const selection = scene.world ? scene.world->get_selected_entities() : nullptr;

        switch (entry.action)
        {
        case builtin_action::pick_open_scene:
            m_mode = palette_mode::pick_scene_open;
            reset_filter();
            return true;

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
                if (auto* v = find_viewport(ctx.windowManager, sceneWin))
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

        case builtin_action::frame_selected:
            if (sceneWin)
            {
                if (auto* v = find_viewport(ctx.windowManager, sceneWin))
                {
                    v->frame_selection();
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
            if (sceneWin)
            {
                ctx.windowManager.create_child_window<viewport>(sceneWin);
            }
            return false;

        case builtin_action::open_hierarchy:
            if (sceneWin &&
                !ctx.windowManager.create_child_window<scene_hierarchy>(sceneWin, window_flags::unique_sibling, {}) &&
                shell)
            {
                shell->focus_panel("hierarchy"_hsv);
            }
            return false;

        case builtin_action::open_inspector:
            if (sceneWin &&
                !ctx.windowManager.create_child_window<inspector>(sceneWin, window_flags::unique_sibling, {}) && shell)
            {
                shell->focus_panel("inspector"_hsv);
            }
            return false;

        case builtin_action::open_history:
            if (sceneWin &&
                !ctx.windowManager.create_child_window<history_window>(sceneWin, window_flags::unique_sibling, {}) &&
                shell)
            {
                shell->focus_panel("history"_hsv);
            }
            return false;

        case builtin_action::open_options:
            if (!ctx.windowManager.create_child_window<options_editor>(parent, window_flags::unique_sibling, {}) &&
                shell)
            {
                shell->focus_panel("options"_hsv);
            }
            return false;

        case builtin_action::open_shortcuts:
            if (!ctx.windowManager.create_child_window<shortcuts_window>(parent, window_flags::unique_sibling, {}) &&
                shell)
            {
                shell->focus_panel("shortcuts"_hsv);
            }
            return false;

        case builtin_action::open_frame_graph:
            if (!ctx.windowManager.create_child_window<frame_graph_window>(parent, window_flags::unique_sibling, {}) &&
                shell)
            {
                shell->focus_panel("frame_graph"_hsv);
            }
            return false;

        case builtin_action::open_frame_capture:
            if (!ctx.windowManager.create_child_window<frame_capture_window>(parent,
                    window_flags::unique_sibling,
                    {}) &&
                shell)
            {
                shell->focus_panel("frame_capture"_hsv);
            }
            return false;

        case builtin_action::spawn_registered:
            if (m_commands && entry.spawnIndex < m_commands->spawnEntityCommands.size() && entities)
            {
                auto& spawnCmd = m_commands->spawnEntityCommands[entry.spawnIndex];
                const auto e = spawnCmd.spawn(*entities);
                if (auto* const p = entities->try_get<position_component>(e))
                {
                    if (auto* v = find_viewport(ctx.windowManager, sceneWin))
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

        const active_scene_context scene = resolve_active_scene(ctx);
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
                else if (m_mode == palette_mode::pick_scene_open)
                {
                    placeholder = "Open scene... (Esc to go back)"_hsv;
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
                    build_command_entries(ctx, scene);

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

                        const ui::layout_id rowId = u.make_id(idx);
                        const bool isSelected = (visibleIdx == m_selectedIndex);
                        if (!entry.enabled)
                        {
                            u.begin_disabled();
                        }

                        const bool clicked = ui::selectable(u,
                            rowId,
                            hashed_string_view{entry.label.c_str()},
                            isSelected);

                        if (!entry.shortcut.empty())
                        {
                            auto scBox = ui::container_builder{}
                                             .width(ui::fit_size())
                                             .height(ui::fit_size())
                                             .floating({
                                                 .anchorId = rowId,
                                                 .anchorPoint = ui::alignment::center_right(),
                                                 .selfPoint = ui::alignment::center_right(),
                                                 .offset = {-10.f, 0.f},
                                             })
                                             .build(u.get_layout());
                            ui::label(u,
                                {},
                                hashed_string_view{entry.shortcut},
                                {.textColor = u.get_theme().textDisabled, .padding = {}});
                        }

                        if (!entry.enabled)
                        {
                            u.end_disabled();
                        }

                        if (entry.enabled && (clicked || (isSelected && activateSelected)))
                        {
                            isOpen = execute_command(ctx, scene, entry);
                            break;
                        }

                        ++visibleIdx;
                    }
                }
                else if (m_mode == palette_mode::pick_scene_open)
                {
                    build_scene_entries();

                    u32 matchCount = 0;
                    for (const auto& s : m_sceneCandidates)
                    {
                        if (contains_icase(s.name, filterView))
                        {
                            ++matchCount;
                        }
                    }

                    const bool activateSelected = handleListNavigation(matchCount);

                    u32 idx = 0;
                    u32 visibleIdx = 0;
                    for (const auto& s : m_sceneCandidates)
                    {
                        ++idx;
                        if (!contains_icase(s.name, filterView))
                        {
                            continue;
                        }

                        const bool isSelected = (visibleIdx == m_selectedIndex);
                        const bool clicked = ui::selectable(u,
                            u.make_id(idx),
                            hashed_string_view{s.name.c_str()},
                            isSelected);

                        if (clicked || (isSelected && activateSelected))
                        {
                            if (m_assetEditorManager)
                            {
                                const auto res = m_assetEditorManager->open_asset(ctx.windowManager,
                                    s.assetId,
                                    g_sceneAssetType);
                                if (!res)
                                {
                                    log::error("Failed to open scene {}", s.name);
                                }
                            }
                            isOpen = false;
                            break;
                        }

                        ++visibleIdx;
                    }
                }
                else
                {
                    build_entity_entries(scene);
                    auto* const entities = scene.world ? scene.world->get_entity_registry() : nullptr;
                    auto* const selection = scene.world ? scene.world->get_selected_entities() : nullptr;
                    auto* const undoStack = scene.undo;
                    auto* const undoCtx = scene.undoCtx;

                    if (entities)
                    {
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
                                else if (m_mode == palette_mode::pick_entity_delete)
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
            }

            ui::end_container(u.get_layout());
        }

        return isOpen;
    }
}
