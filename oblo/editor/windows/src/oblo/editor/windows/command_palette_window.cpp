#include <oblo/editor/windows/command_palette_window.hpp>

#include <oblo/core/array_size.hpp>
#include <oblo/editor/service_context.hpp>
#include <oblo/editor/services/editor_world.hpp>
#include <oblo/editor/services/registered_commands.hpp>
#include <oblo/editor/services/scene_undo.hpp>
#include <oblo/editor/services/selected_entities.hpp>
#include <oblo/editor/services/undo_stack.hpp>
#include <oblo/editor/ui/ui_shell.hpp>
#include <oblo/editor/window_manager.hpp>
#include <oblo/editor/window_update_context.hpp>
#include <oblo/editor/windows/viewport.hpp>
#include <oblo/scene/components/position_component.hpp>

#include <cctype>

namespace oblo::editor
{
    namespace
    {
        const auto PalettePopupId = "command_palette_window";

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

        m_filterLen = 0;
        m_filterBuf[0] = '\0';
        m_selectedIndex = 0;
        m_focusSearch = true;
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

                ui::text_input(u,
                    searchId,
                    m_filterBuf,
                    m_filterLen,
                    u32(array_size(m_filterBuf) - 1),
                    "Search commands..."_hsv);

                auto scroll = ui::scroll_area(u,
                    u.make_id("cmd_list"),
                    {.width = ui::percent_size(1.f), .height = ui::percent_size(1.f)});

                const string_view filterView{m_filterBuf, m_filterLen};

                if (m_commands)
                {
                    // Count matching commands for wrap-around keyboard navigation.
                    u32 matchCount = 0;
                    for (const auto& spawnCmd : m_commands->spawnEntityCommands)
                    {
                        if (contains_icase(spawnCmd.name, filterView))
                        {
                            ++matchCount;
                        }
                    }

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

                    const bool activateSelected = u.key_pressed_this_frame(keyboard_key::enter);

                    u32 idx = 0;
                    u32 visibleIdx = 0;
                    for (auto& spawnCmd : m_commands->spawnEntityCommands)
                    {
                        ++idx;
                        if (!contains_icase(spawnCmd.name, filterView))
                        {
                            continue;
                        }

                        const bool isSelected = (visibleIdx == m_selectedIndex);
                        const bool clicked =
                            ui::selectable(u, u.make_id(idx), hashed_string_view{spawnCmd.name}, isSelected);

                        if (clicked || (isSelected && activateSelected))
                        {
                            auto* const entities = m_editorWorld->get_entity_registry();
                            const auto e = spawnCmd.spawn(*entities);
                            if (auto* const p = entities->try_get<position_component>(e))
                            {
                                if (auto* v = find_viewport(ctx.windowManager,
                                        ctx.windowManager.get_parent(ctx.windowHandle)))
                                {
                                    p->value = v->get_spawn_location();
                                }
                            }

                            if (auto* undoStack = ctx.services.find<undo_stack>())
                            {
                                if (auto* undoCtx = ctx.services.find<scene_undo_context>())
                                {
                                    undoStack->push_executed(allocate_unique<create_entity_command>(*undoCtx,
                                        e,
                                        spawnCmd.name ? string_view{spawnCmd.name} : string_view{"Spawn Entity"}));
                                }
                            }

                            auto* const selection = m_editorWorld->get_selected_entities();
                            selection->clear();
                            selection->add(e);
                            selection->push_refresh_event();

                            isOpen = false;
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
