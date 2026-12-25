#include <oblo/editor/windows/options_editor.hpp>

#include <IconsFontAwesome6.h>

#include <oblo/core/array_size.hpp>
#include <oblo/core/dynamic_array.hpp>
#include <oblo/core/iterator/handle_range.hpp>
#include <oblo/core/string/cstring_view.hpp>
#include <oblo/core/string/string_view.hpp>
#include <oblo/core/utility.hpp>
#include <oblo/editor/service_context.hpp>
#include <oblo/editor/ui/ui_shell.hpp>
#include <oblo/editor/window_update_context.hpp>
#include <oblo/options/options_manager.hpp>

#include <algorithm>
#include <cstring>

namespace oblo::editor
{
    options_editor::~options_editor() = default;

    void options_editor::init(const window_update_context& ctx)
    {
        m_options = ctx.services.find<options_manager>();
        m_filterBuf[0] = '\0';
        m_filterLen = 0;
        m_focusFilter = true;
        OBLO_ASSERT(m_options);
    }

    bool options_editor::update(const window_update_context& ctx)
    {
        bool isOpen{true};
        auto* const shell = ctx.services.find<ui_shell>();
        if (!shell || !m_options)
        {
            return isOpen;
        }

        if (shell->begin_panel("options"_hsv, "Options", &isOpen, ui::dock_zone::none))
        {
            ui::context& u = shell->ui();
            const ui::theme& t = u.get_theme();
            auto editorLayer = m_options->get_highest_layer();

            {
                auto root = ui::panel(u,
                    u.make_id("options_root"),
                    {
                        .backgroundColor = t.panelBg,
                        .cornerRadius = 0.f,
                        .padding = {8.f, 8.f, 8.f, 8.f},
                        .direction = ui::layout_direction::top_to_bottom,
                        .gap = 6.f,
                        .width = ui::percent_size(1.f),
                        .height = ui::percent_size(1.f),
                    });

            const ui::layout_id filterId = u.make_id("options_filter");
            if (m_focusFilter)
            {
                u.focus_text_input(filterId);
                m_focusFilter = false;
            }

            ui::filter_input(u,
                filterId,
                m_filterBuf,
                m_filterLen,
                u32(array_size(m_filterBuf) - 1),
                "Filter options..."_hsv,
                {.width = ui::percent_size(1.f)});

            const string_view filterView{m_filterBuf, m_filterLen};
            const bool isFiltering = !filterView.empty();

            struct option_item
            {
                h32<option> handle{};
                cstring_view category{};
                cstring_view name{};
            };

            dynamic_array<option_item> items;
            for (const auto opt : m_options->get_options_range())
            {
                if (!m_options->get_option_value(opt))
                {
                    continue;
                }

                const cstring_view rawCat = m_options->get_option_category(opt);
                const cstring_view cat = rawCat.empty() ? cstring_view{"General"} : rawCat;
                const cstring_view name = m_options->get_option_name(opt);

                if (isFiltering && !contains_icase(name, filterView) && !contains_icase(cat, filterView))
                {
                    continue;
                }

                items.push_back({.handle = opt, .category = cat, .name = name});
            }

            std::sort(items.begin(),
                items.end(),
                [](const option_item& a, const option_item& b)
                {
                    const int catCmp = std::strcmp(a.category.c_str(), b.category.c_str());
                    if (catCmp != 0)
                    {
                        return catCmp < 0;
                    }
                    return std::strcmp(a.name.c_str(), b.name.c_str()) < 0;
                });

            {
                auto scroll = ui::scroll_area(u,
                    u.make_id("options_scroll"),
                    {.gap = 4.f, .width = ui::percent_size(1.f), .height = ui::fill_size()});

                if (items.empty())
                {
                    ui::label(u, {}, "No matching options"_hsv, {.textColor = t.textDisabled});
                }

                usize idx = 0;
                while (idx < items.size())
                {
                    const cstring_view category = items[idx].category;
                    usize groupEnd = idx;
                    while (groupEnd < items.size() && items[groupEnd].category == category)
                    {
                        ++groupEnd;
                    }

                    const ui::layout_id hdrId = u.make_id(u32(hashed_string_view{category}.hash()));
                    const bool expanded = isFiltering
                        ? true
                        : ui::collapsing_header(u, hdrId, hashed_string_view{category}, true);

                    if (isFiltering)
                    {
                        ui::label(u, hdrId, hashed_string_view{category}, {.textColor = t.textDisabled});
                    }

                    if (expanded)
                    {
                        for (usize i = idx; i < groupEnd; ++i)
                        {
                            const auto& item = items[i];
                            const expected value = m_options->get_option_value(item.handle);
                            if (!value)
                            {
                                continue;
                            }

                            const bool isOverridden = bool{m_options->get_option_value(editorLayer, item.handle)};
                            const ui::id_scope idScope{u, item.handle.value};
                            const ui::layout_id rowId = u.make_id("row");

                            auto row = ui::container_builder{}
                                           .id(rowId)
                                           .direction(ui::layout_direction::left_to_right)
                                           .width(ui::percent_size(1.f))
                                           .height(ui::fixed_size(28.f))
                                           .padding({10.f, 180.f, 2.f, 2.f})
                                           .align_y(ui::alignment_y::center)
                                           .build(u.get_layout());

                            // Name
                            ui::label(u,
                                u.make_id("name"),
                                hashed_string_view{item.name},
                                {.width = ui::percent_size(1.f), .ellipsis = true});

                            // Value + Reset right-anchored
                            {
                                auto rightGroup = ui::container_builder{}
                                                      .direction(ui::layout_direction::left_to_right)
                                                      .width(ui::fit_size())
                                                      .height(ui::fixed_size(22.f))
                                                      .gap(6.f)
                                                      .align_y(ui::alignment_y::center)
                                                      .floating({
                                                          .anchorId = rowId,
                                                          .anchorPoint = ui::alignment::center_right(),
                                                          .selfPoint = ui::alignment::center_right(),
                                                          .offset = {-4.f, 0.f},
                                                      })
                                                      .build(u.get_layout());

                                {
                                    auto valCol = ui::container_builder{}
                                                      .width(ui::fixed_size(140.f))
                                                      .height(ui::fixed_size(22.f))
                                                      .align_y(ui::alignment_y::center)
                                                      .build(u.get_layout());

                                    switch (value->get_kind())
                                    {
                                    case property_kind::boolean:
                                        if (bool v = value->get_bool(); ui::checkbox(u, u.make_id("val"), v, ""_hsv))
                                        {
                                            m_options->set_option_value(editorLayer,
                                                item.handle,
                                                property_value_wrapper{v})
                                                .assert_value();
                                        }
                                        break;

                                    case property_kind::u32: {
                                        const auto [minV, maxV] = m_options->get_option_value_ranges(item.handle);
                                        const f32 minF =
                                            minV.get_kind() == property_kind::u32 ? f32(minV.get_u32()) : 0.f;
                                        const f32 maxF =
                                            maxV.get_kind() == property_kind::u32 ? f32(maxV.get_u32()) : 0.f;
                                        i64 v = value->get_u32();
                                        if (ui::drag_int(u, u.make_id("val"), v, 1.f, minF, maxF, ui::percent_size(1.f)))
                                        {
                                            const u32 newV = v < 0 ? 0u : u32(v);
                                            m_options->set_option_value(editorLayer,
                                                item.handle,
                                                property_value_wrapper{newV})
                                                .assert_value();
                                        }
                                        break;
                                    }

                                    case property_kind::f32: {
                                        const auto [minV, maxV] = m_options->get_option_value_ranges(item.handle);
                                        const f32 minF =
                                            minV.get_kind() == property_kind::f32 ? minV.get_f32() : 0.f;
                                        const f32 maxF =
                                            maxV.get_kind() == property_kind::f32 ? maxV.get_f32() : 0.f;
                                        f32 fv = value->get_f32();
                                        if (ui::drag_float(u,
                                                u.make_id("val"),
                                                fv,
                                                0.1f,
                                                minF,
                                                maxF,
                                                ui::percent_size(1.f)))
                                        {
                                            m_options->set_option_value(editorLayer,
                                                item.handle,
                                                property_value_wrapper{fv})
                                                .assert_value();
                                        }
                                        break;
                                    }

                                    default:
                                        break;
                                    }
                                }

                                // Compact Reset icon button
                                {
                                    const ui::layout_id resetId = u.make_id("reset");
                                    const bool hov = isOverridden && u.is_hovered(resetId);
                                    auto resetBtn =
                                        ui::container_builder{}
                                            .id(resetId)
                                            .width(ui::fixed_size(24.f))
                                            .height(ui::fixed_size(22.f))
                                            .background_color(hov ? t.frameBgHovered : ui::color{0.f, 0.f, 0.f, 0.f})
                                            .corner_radius(3.f)
                                            .align(ui::alignment::center())
                                            .build(u.get_layout());

                                    ui::label(u,
                                        {},
                                        hashed_string_view{ICON_FA_ROTATE_LEFT},
                                        {
                                            .textColor = isOverridden ? t.text : t.textDisabled,
                                            .padding = {},
                                        });

                                    if (isOverridden && u.was_clicked(resetId))
                                    {
                                        m_options->clear_option_value(editorLayer, item.handle).assert_value();
                                    }
                                }
                            }
                        }
                    }

                    idx = groupEnd;
                }
            }
            }

            shell->end_panel();
        }

        if (!isOpen)
        {
            shell->remove_panel("options"_hsv);
        }

        return isOpen;
    }
}
