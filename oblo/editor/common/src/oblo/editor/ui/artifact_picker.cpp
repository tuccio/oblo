#include <oblo/editor/ui/artifact_picker.hpp>

#include <oblo/asset/asset_meta.hpp>
#include <oblo/asset/asset_registry.hpp>
#include <oblo/core/formatters/uuid_formatter.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/editor/data/drag_and_drop_payload.hpp>
#include <oblo/editor/services/asset_editor_manager.hpp>
#include <oblo/log/log.hpp>
#include <oblo/resource/resource_ptr.hpp>
#include <oblo/resource/resource_registry.hpp>
#include <oblo/ui/ui.hpp>

namespace oblo::editor
{
    namespace
    {
        void make_artifact_name(
            string_builder& builder, const uuid& id, artifact_meta& meta, const asset_registry& registry)
        {
            if (id.is_nil())
            {
                builder.append("None");
            }
            else if (registry.find_artifact_by_id(id, meta))
            {
                if (!registry.get_asset_name(meta.assetId, builder))
                {
                    OBLO_ASSERT(false);
                    builder.format("Unknown Asset");
                }

                builder.format("/{}", meta.name);
            }
            else
            {
                builder.format("{}", id);
            }
        }

        void make_artifact_name(string_builder& builder, const uuid& id, const resource_registry&)
        {
            if (id.is_nil())
            {
                builder.append("None");
            }
            else
            {
                builder.format("{}", id);
            }
        }
    }

    artifact_picker::artifact_picker(asset_registry& registry, asset_editor_manager* assetEditors) :
        m_assetRegistry{&registry}, m_assetEditors{assetEditors}
    {
    }

    artifact_picker::artifact_picker(const resource_registry& registry, asset_editor_manager* assetEditors) :
        m_resourceRegistry{&registry}, m_assetEditors{assetEditors}
    {
    }

    uuid artifact_picker::get_current_ref() const
    {
        return m_currentRef;
    }

    void artifact_picker::set_window_manager(window_manager* wm)
    {
        m_windowManager = wm;
    }

    bool artifact_picker::draw(ui::context& ctx, int uiId, const uuid& type, const uuid& ref)
    {
        m_currentRef = ref;

        ctx.push_id(u32(uiId));
        artifact_meta meta;
        string_builder builder;

        if (m_assetRegistry)
        {
            make_artifact_name(builder, m_currentRef, meta, *m_assetRegistry);
        }
        else if (m_resourceRegistry)
        {
            make_artifact_name(builder, m_currentRef, *m_resourceRegistry);
        }

        const ui::layout_id btnId = ctx.make_id("picker_btn");
        const ui::layout_id popupId = ctx.make_id("picker_popup");

        const ui::theme& t = ctx.get_theme();
        const bool hov = ctx.is_hovered(btnId);
        const bool isOpen = ctx.is_popup_open(popupId);

        {
            auto comboBox = ui::container_builder{}
                                .id(btnId)
                                .direction(ui::layout_direction::left_to_right)
                                .width(ui::percent_size(1.f))
                                .height(ui::fixed_size(24.f))
                                .background_color((hov || isOpen) ? t.frameBgHovered : t.frameBg)
                                .border_color(isOpen ? t.accent : t.border)
                                .border_width(1.f)
                                .corner_radius(t.cornerRadius)
                                .padding({6.f, 22.f, 0.f, 0.f})
                                .align_y(ui::alignment_y::center)
                                .clip_children(true)
                                .build(ctx.get_layout());

            ui::label(ctx,
                {},
                builder.as<hashed_string_view>(),
                {
                    .textColor = m_currentRef.is_nil() ? t.textDisabled : t.text,
                });
        }

        {
            ui::rect btnRect{};
            if (ctx.get_last_frame_rect(btnId, btnRect))
            {
                const vec2 center{btnRect.x + btnRect.width - 11.f, btnRect.y + btnRect.height * 0.5f};
                ui::draw_chevron(ctx, center, 3.5f, true, hov ? t.text : t.textDisabled, 1.5f, 2.f);
            }
        }

        if (ctx.was_clicked(btnId))
        {
            if (isOpen)
            {
                ui::close_popup(ctx, popupId);
            }
            else
            {
                ui::open_popup(ctx, popupId);
            }
        }

        bool selectionChanged = false;

        if (ui::begin_popup_anchored(
                ctx, popupId, btnId, ui::alignment::bottom_left(), ui::alignment::top_left(), {0.f, 2.f}))
        {
            const ui::text_input_style filterStyle{
                .backgroundColor = t.frameBg,
                .focusedBackgroundColor = t.frameBgHovered,
                .textColor = t.text,
                .placeholderColor = t.textDisabled,
                .cornerRadius = 3.f,
                .padding = {6.f, 6.f, 4.f, 4.f},
                .width = ui::fixed_size(240.f),
            };

            ui::text_input(ctx,
                ctx.make_id("picker_filter"),
                m_filterBuf,
                m_uiFilterLen,
                u32(sizeof(m_filterBuf) - 1),
                m_uiFilterState,
                "Filter..."_hsv,
                filterStyle);
            m_filterBuf[m_uiFilterLen] = '\0';

            const string_view filterStr{m_filterBuf, m_uiFilterLen};
            auto matches_filter = [&](string_view name) -> bool
            {
                if (filterStr.empty())
                {
                    return true;
                }
                for (usize i = 0; i + filterStr.size() <= name.size(); ++i)
                {
                    bool match = true;
                    for (usize j = 0; j < filterStr.size(); ++j)
                    {
                        const char a = name[i + j];
                        const char b = filterStr[j];
                        const char la = (a >= 'A' && a <= 'Z') ? char(a + 32) : a;
                        const char lb = (b >= 'A' && b <= 'Z') ? char(b + 32) : b;
                        if (la != lb)
                        {
                            match = false;
                            break;
                        }
                    }
                    if (match)
                    {
                        return true;
                    }
                }
                return false;
            };

            auto scroll = ui::scroll_area(ctx,
                ctx.make_id("picker_scroll"),
                {.width = ui::fixed_size(240.f), .height = ui::fixed_size(200.f)});

            if (matches_filter("None") &&
                ui::selectable(ctx, ctx.make_id("none"), "None"_hsv, m_currentRef.is_nil()))
            {
                m_currentRef = {};
                selectionChanged = true;
                ui::close_popup(ctx, popupId);
            }

            if (m_assetRegistry)
            {
                u32 idx = 0;
                m_assetRegistry->iterate_artifacts_by_type(type,
                    [&](const uuid&, const uuid& artifactId)
                    {
                        ++idx;
                        builder.clear();
                        make_artifact_name(builder, artifactId, meta, *m_assetRegistry);

                        if (!matches_filter(builder.view()))
                        {
                            return true;
                        }

                        if (ui::selectable(
                                ctx, ctx.make_id(idx), builder.as<hashed_string_view>(), artifactId == m_currentRef))
                        {
                            m_currentRef = artifactId;
                            selectionChanged = true;
                            ui::close_popup(ctx, popupId);
                        }

                        return true;
                    });
            }

            ui::end_popup(ctx);
        }

        ctx.pop_id();
        return selectionChanged;
    }
}