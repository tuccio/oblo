#include <oblo/editor/windows/options_editor.hpp>

#include <oblo/core/formatters/uuid_formatter.hpp>
#include <oblo/core/iterator/handle_range.hpp>
#include <oblo/core/string/cstring_view.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/core/utility.hpp>
#include <oblo/editor/service_context.hpp>
#include <oblo/editor/window_update_context.hpp>
#include <oblo/options/options_manager.hpp>
#include <oblo/renderer/graph/frame_graph.hpp>

#include <imgui.h>

namespace oblo::editor
{
    options_editor::~options_editor()
    {
        if (m_frameGraph)
        {
            m_uiHost.shutdown(*m_frameGraph);
        }
    }

    void options_editor::init(const window_update_context& ctx)
    {
        m_options = ctx.services.find<options_manager>();
        OBLO_ASSERT(m_options);

        m_frameGraph = ctx.services.find<frame_graph>();
        if (m_frameGraph)
        {
            m_uiHost.init(*m_frameGraph);
        }
    }

    bool options_editor::update(const window_update_context&)
    {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{});
        bool isOpen{true};

        if (ImGui::Begin("Options", &isOpen, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse))
        {
            if (m_frameGraph && m_uiHost.begin_frame(ImGui::GetIO().DeltaTime))
            {
                namespace ui = ::oblo::ui;
                ui::context& u = m_uiHost.ui();
                auto editorLayer = m_options->get_highest_layer();

                {
                    auto scroll = ui::scroll_area(u,
                        u.make_id("options_scroll"),
                        {.width = ui::percent_size(1.f), .height = ui::percent_size(1.f)});

                    if (ui::begin_table(u, u.make_id("options_table"), 3))
                    {
                        ui::table_setup_column(u, 0, "Name"_hsv, 2.f);
                        ui::table_setup_column(u, 1, "Value"_hsv, 1.f);
                        ui::table_setup_column(u, 2, "Reset"_hsv, 0.f, 70.f);
                        ui::table_headers_row(u);

                        for (const auto option : m_options->get_options_range())
                        {
                            const auto value = m_options->get_option_value(option);
                            if (!value)
                            {
                                continue;
                            }

                            u.push_id(option.value);
                            const cstring_view name = m_options->get_option_name(option);

                            ui::table_next_row(u);

                            ui::table_set_column_index(u, 0);
                            ui::label(u, u.make_id("name"), hashed_string_view{name});

                            ui::table_set_column_index(u, 1);
                            switch (value->get_kind())
                            {
                            case property_kind::boolean:
                                if (bool v = value->get_bool(); ui::checkbox(u, u.make_id("val"), v, ""_hsv))
                                {
                                    m_options->set_option_value(editorLayer, option, property_value_wrapper{v})
                                        .assert_value();
                                }
                                break;

                            case property_kind::u32: {
                                const auto [minV, maxV] = m_options->get_option_value_ranges(option);
                                const f32 minF = minV.get_kind() == property_kind::u32 ? f32(minV.get_u32()) : 0.f;
                                const f32 maxF = maxV.get_kind() == property_kind::u32 ? f32(maxV.get_u32()) : 0.f;
                                f32 fv = f32(value->get_u32());
                                if (ui::drag_float(u, u.make_id("val"), fv, 1.f, minF, maxF))
                                {
                                    const u32 newV = fv < 0.f ? 0u : u32(fv + 0.5f);
                                    m_options->set_option_value(editorLayer, option, property_value_wrapper{newV})
                                        .assert_value();
                                }
                                break;
                            }

                            case property_kind::f32: {
                                const auto [minV, maxV] = m_options->get_option_value_ranges(option);
                                const f32 minF = minV.get_kind() == property_kind::f32 ? minV.get_f32() : 0.f;
                                const f32 maxF = maxV.get_kind() == property_kind::f32 ? maxV.get_f32() : 0.f;
                                f32 fv = value->get_f32();
                                if (ui::drag_float(u, u.make_id("val"), fv, 0.1f, minF, maxF))
                                {
                                    m_options->set_option_value(editorLayer, option, property_value_wrapper{fv})
                                        .assert_value();
                                }
                                break;
                            }

                            default:
                                break;
                            }

                            ui::table_set_column_index(u, 2);
                            if (ui::button(u, u.make_id("reset"), "Reset"_hsv))
                            {
                                m_options->clear_option_value(editorLayer, option).assert_value();
                            }

                            u.pop_id();
                        }

                        ui::end_table(u);
                    }
                }

                m_uiHost.end_frame(*m_frameGraph);
            }
        }

        ImGui::End();
        ImGui::PopStyleVar();

        return isOpen;
    }
}
