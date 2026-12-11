#include <oblo/editor/windows/command_palette_window.hpp>

#include <oblo/core/array_size.hpp>
#include <oblo/editor/service_context.hpp>
#include <oblo/editor/services/editor_world.hpp>
#include <oblo/editor/services/registered_commands.hpp>
#include <oblo/editor/services/selected_entities.hpp>
#include <oblo/editor/window_manager.hpp>
#include <oblo/editor/window_update_context.hpp>
#include <oblo/editor/windows/viewport.hpp>
#include <oblo/renderer/graph/frame_graph.hpp>
#include <oblo/scene/components/position_component.hpp>

#include <imgui.h>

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

        bool matches_filter(string_view haystack, string_view needle)
        {
            if (needle.empty())
            {
                return true;
            }
            if (needle.size() > haystack.size())
            {
                return false;
            }
            for (usize i = 0; i + needle.size() <= haystack.size(); ++i)
            {
                bool ok = true;
                for (usize j = 0; j < needle.size(); ++j)
                {
                    if (std::tolower(u8(haystack[i + j])) != std::tolower(u8(needle[j])))
                    {
                        ok = false;
                        break;
                    }
                }
                if (ok)
                {
                    return true;
                }
            }
            return false;
        }
    }

    command_palette_window::~command_palette_window()
    {
        if (m_frameGraph)
        {
            m_uiHost.shutdown(*m_frameGraph);
        }
    }

    void command_palette_window::init(const window_update_context& ctx)
    {
        m_commands = ctx.services.find<registered_commands>();
        m_editorWorld = ctx.services.find<editor_world>();
        OBLO_ASSERT(m_editorWorld);

        m_filterLen = 0;
        m_filterBuf[0] = '\0';
        m_selectedIndex = 0;
        m_filterState = {.focused = true};

        m_frameGraph = ctx.services.find<frame_graph>();
        if (m_frameGraph)
        {
            m_uiHost.init(*m_frameGraph);
        }
    }

    bool command_palette_window::update(const window_update_context& ctx)
    {
        bool isOpen{true};

        ImGui::OpenPopup(PalettePopupId);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{});

        if (ImGui::BeginPopupModal(PalettePopupId,
                &isOpen,
                ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                    ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar))
        {
            auto* const vp = ImGui::GetWindowViewport();
            const auto center = vp->GetCenter();
            const f32 width = 800.f;
            const f32 height = 500.f;

            ImGui::SetWindowPos(ImVec2{center.x - width * .5f, center.y - height * .5f});
            ImGui::SetWindowSize({width, height});

            if (ImGui::IsKeyPressed(ImGuiKey_Escape))
            {
                isOpen = false;
            }

            if (m_frameGraph && m_uiHost.begin_frame(ImGui::GetIO().DeltaTime))
            {
                namespace ui = ::oblo::ui;
                ui::context& u = m_uiHost.ui();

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

                    ui::text_input(u,
                        u.make_id("search"),
                        m_filterBuf,
                        m_filterLen,
                        u32(array_size(m_filterBuf) - 1),
                        m_filterState,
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
                            if (matches_filter(spawnCmd.name, filterView))
                            {
                                ++matchCount;
                            }
                        }

                        if (matchCount > 0)
                        {
                            const bool shift = u.key_down(keyboard_key::left_shift) || u.key_down(keyboard_key::right_shift);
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
                            if (!matches_filter(spawnCmd.name, filterView))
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
                                    if (auto* v = find_viewport(
                                            ctx.windowManager, ctx.windowManager.get_parent(ctx.windowHandle)))
                                    {
                                        p->value = v->get_spawn_location();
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

                m_uiHost.end_frame(*m_frameGraph);
            }

            ImGui::EndPopup();
        }

        ImGui::PopStyleVar();

        return isOpen && ImGui::IsPopupOpen(PalettePopupId);
    }
}
