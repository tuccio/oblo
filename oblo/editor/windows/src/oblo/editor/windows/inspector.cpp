#include <oblo/editor/windows/inspector.hpp>

#include <oblo/core/string/string_builder.hpp>
#include <oblo/ecs/component_type_desc.hpp>
#include <oblo/ecs/entity_registry.hpp>
#include <oblo/editor/providers/inspector_extension_provider.hpp>
#include <oblo/editor/service_context.hpp>
#include <oblo/editor/services/component_factory.hpp>
#include <oblo/editor/services/editor_world.hpp>
#include <oblo/editor/services/scene_undo.hpp>
#include <oblo/editor/services/selected_entities.hpp>
#include <oblo/editor/services/undo_stack.hpp>
#include <oblo/editor/ui/artifact_picker.hpp>
#include <oblo/editor/ui/property_table.hpp>
#include <oblo/editor/ui/ui_shell.hpp>
#include <oblo/editor/utility/data_inspector.hpp>
#include <oblo/editor/utility/entity_utility.hpp>
#include <oblo/editor/window_update_context.hpp>
#include <oblo/modules/module_manager.hpp>

namespace oblo::editor
{
    struct inspector::data_inspector_ctx
    {
        explicit data_inspector_ctx(const reflection::reflection_registry& reflection,
            asset_registry& assetRegistry,
            asset_editor_manager* assetEditors) : picker{assetRegistry, assetEditors}
        {
            inspector.init(&reflection, &picker);

            for (auto* const provider : module_manager::get().find_services<inspector_extension_provider>())
            {
                if (provider)
                {
                    provider->fetch(extensions);
                }
            }
        }

        artifact_picker picker;
        data_inspector inspector;
        deque<inspector_extension_descriptor> extensions;
        char addCompFilter[128]{};
        u32 addCompFilterLen{};
        bool focusAddCompFilter{};
    };

    inspector::inspector() = default;

    inspector::~inspector() = default;

    bool inspector::init(const window_update_context& ctx)
    {
        m_propertyRegistry = ctx.services.find<const property_registry>();
        m_reflection = ctx.services.find<const reflection::reflection_registry>();
        m_editorWorld = ctx.services.find<const editor_world>();
        m_factory = ctx.services.find<component_factory>();

        auto* assetRegistry = ctx.services.find<asset_registry>();

        if (!m_propertyRegistry || !m_reflection || !m_editorWorld || !m_factory || !assetRegistry)
        {
            return false;
        }

        m_ctx = allocate_unique<data_inspector_ctx>(*m_reflection,
            *assetRegistry,
            ctx.services.find<asset_editor_manager>());

        return true;
    }

    bool inspector::update(const window_update_context& ctx)
    {
        string_builder builder;
        bool open{true};

        auto* const shell = ctx.services.find<ui_shell>();
        if (!shell)
        {
            return open;
        }

        if (shell->begin_panel("inspector"_hsv, "Inspector", &open, ui::dock_zone::right))
        {
            m_ctx->picker.set_window_manager(&ctx.windowManager);

            ui::context& uiCtx = shell->ui();

            auto* const selectionService = m_editorWorld->get_selected_entities();
            const span selectedEntities = selectionService->get();
            auto* const entityRegistry = m_editorWorld->get_entity_registry();
            const auto& typeRegistry = entityRegistry->get_type_registry();
            auto* const undoStack = ctx.services.find<undo_stack>();
            auto* const undoCtx = ctx.services.find<scene_undo_context>();

            {
                auto root = ui::panel(uiCtx,
                    uiCtx.make_id("inspector_root"),
                    {
                        .backgroundColor = uiCtx.get_theme().panelBg,
                        .cornerRadius = 0.f,
                        .padding = {8.f, 8.f, 8.f, 8.f},
                        .direction = ui::layout_direction::top_to_bottom,
                        .gap = 8.f,
                        .width = ui::percent_size(1.f),
                        .height = ui::percent_size(1.f),
                    });

                if (!selectedEntities.empty())
                {
                    const ui::layout_id addBtnId = uiCtx.make_id("add_comp_btn");
                    const ui::layout_id addPopupId = uiCtx.make_id("add_comp_popup");

                    if (ui::button(uiCtx, addBtnId, "+ Add Component"_hsv, {.width = ui::percent_size(1.f)}))
                    {
                        m_ctx->addCompFilter[0] = '\0';
                        m_ctx->addCompFilterLen = 0;
                        m_ctx->focusAddCompFilter = true;
                        ui::open_popup(uiCtx, addPopupId);
                    }

                    ui::rect btnRect{};
                    vec2 popupPos{};
                    if (uiCtx.get_last_frame_rect(addBtnId, btnRect))
                    {
                        popupPos = {btnRect.x, btnRect.y + btnRect.height + 4.f};
                    }

                    if (ui::begin_popup(uiCtx, addPopupId, popupPos))
                    {
                        const f32 popupInnerW = max(btnRect.width - 12.f, 260.f);
                        const ui::theme& t = uiCtx.get_theme();

                        auto popupBody = ui::container_builder{}
                                             .direction(ui::layout_direction::top_to_bottom)
                                             .width(ui::fixed_size(popupInnerW))
                                             .height(ui::fit_size())
                                             .gap(6.f)
                                             .build(uiCtx.get_layout());

                        const ui::layout_id filterId = uiCtx.make_id("add_comp_filter");
                        if (m_ctx->focusAddCompFilter)
                        {
                            uiCtx.focus_text_input(filterId);
                            m_ctx->focusAddCompFilter = false;
                        }

                        ui::filter_input(uiCtx,
                            filterId,
                            m_ctx->addCompFilter,
                            m_ctx->addCompFilterLen,
                            sizeof(m_ctx->addCompFilter) - 1,
                            "Filter components..."_hsv,
                            {.width = ui::percent_size(1.f)});

                        {
                            auto sep = ui::container_builder{}
                                           .width(ui::percent_size(1.f))
                                           .height(ui::fixed_size(1.f))
                                           .background_color(t.border)
                                           .build(uiCtx.get_layout());
                        }

                        const string_view filterView{m_ctx->addCompFilter, m_ctx->addCompFilterLen};
                        const bool submitFirst = uiCtx.key_pressed_this_frame(keyboard_key::enter);
                        bool added = false;
                        u32 availableCount = 0;
                        u32 matchCount = 0;

                        {
                            auto listScroll = ui::scroll_area(uiCtx,
                                uiCtx.make_id("add_comp_scroll"),
                                {
                                    .gap = 2.f,
                                    .width = ui::percent_size(1.f),
                                    .height = ui::fixed_size(260.f),
                                });

                            ecs::component_type type{};
                            for (const auto& component : typeRegistry.get_component_types())
                            {
                                ++type.value;

                                bool allHaveComponent = true;
                                for (const auto e : selectedEntities)
                                {
                                    if (e && entityRegistry->contains(e) && !entityRegistry->try_get(e, type))
                                    {
                                        allHaveComponent = false;
                                        break;
                                    }
                                }

                                if (allHaveComponent)
                                {
                                    continue;
                                }

                                ++availableCount;

                                if (!filterView.empty() && !contains_icase(component.type.name, filterView))
                                {
                                    continue;
                                }

                                ++matchCount;
                                builder.clear().append(component.type.name);

                                const bool clicked =
                                    ui::selectable(uiCtx, uiCtx.make_id(type.value), builder.as<hashed_string_view>());
                                if (clicked || (submitFirst && !added && matchCount == 1))
                                {
                                    if (undoStack && undoCtx && selectedEntities.size() > 1)
                                    {
                                        undoStack->begin_group("Add Component");
                                    }

                                    for (const auto e : selectedEntities)
                                    {
                                        if (e && entityRegistry->contains(e) && !entityRegistry->try_get(e, type))
                                        {
                                            m_factory->add(*entityRegistry, e, type);
                                            if (undoStack && undoCtx)
                                            {
                                                undoStack->push_executed<add_component_command>(
                                                    string_builder{}.format("Add {}", component.type.name).view(),
                                                    *undoCtx,
                                                    e,
                                                    type);
                                            }
                                        }
                                    }

                                    if (undoStack && undoCtx && selectedEntities.size() > 1)
                                    {
                                        undoStack->end_group();
                                    }

                                    added = true;
                                    ui::close_popup(uiCtx, addPopupId);
                                    break;
                                }
                            }

                            if (matchCount == 0)
                            {
                                ui::label(uiCtx,
                                    {},
                                    availableCount == 0 ? "All components already added"_hsv
                                                        : "No matching components"_hsv,
                                    {.textColor = t.textDisabled});
                            }
                        }

                        ui::end_popup(uiCtx);
                    }
                }

                auto scroll = ui::scroll_area(uiCtx,
                    uiCtx.make_id("inspector_scroll"),
                    {.width = ui::percent_size(1.f), .height = ui::fill_size()});

                property_table::set_ui_context(&uiCtx);
                m_ctx->inspector.set_undo_targets(undoStack, undoCtx);
                m_ctx->inspector.begin();

                for (const auto e : selectedEntities)
                {
                    if (e && entityRegistry->contains(e))
                    {
                        auto* const entityName = entity_utility::get_name_cstr(*entityRegistry, e);
                        builder.clear().format("  [Entity id: {}]", e.value);

                        const ui::text_span headerSpans[] = {
                            {.text = entityName ? entityName : "Entity", .color = uiCtx.get_theme().text},
                            {.text = builder.view(), .color = uiCtx.get_theme().textDisabled},
                        };
                        ui::rich_label(uiCtx, uiCtx.make_id("ent_hdr"), headerSpans);

                        const span components = entityRegistry->get_component_types(e);

                        for (const ecs::component_type type : components)
                        {
                            const auto& desc = typeRegistry.get_component_type_desc(type);
                            builder.clear().append(desc.type.name);

                            uiCtx.push_id(type.value);

                            bool wasDeleted = false;
                            const ui::layout_id hdrId = uiCtx.make_id("comp_hdr");

                            ui::collapsing_header(uiCtx, hdrId, builder.as<hashed_string_view>(), true);

                            const ui::layout_id menuBtnId = uiCtx.make_id("comp_menu_btn");
                            const ui::layout_id menuPopupId = uiCtx.make_id("comp_menu_popup");

                            {
                                const bool hovMenu = uiCtx.is_hovered(menuBtnId);
                                auto hamburger =
                                    ui::container_builder{}
                                        .id(menuBtnId)
                                        .direction(ui::layout_direction::top_to_bottom)
                                        .width(ui::fixed_size(22.f))
                                        .height(ui::fixed_size(20.f))
                                        .background_color(
                                            hovMenu ? uiCtx.get_theme().frameBgHovered : ui::color{0.f, 0.f, 0.f, 0.f})
                                        .corner_radius(3.f)
                                        .gap(2.5f)
                                        .align(ui::alignment::center())
                                        .floating({
                                            .anchorId = hdrId,
                                            .anchorPoint = {ui::alignment_x::right, ui::alignment_y::center},
                                            .selfPoint = {ui::alignment_x::right, ui::alignment_y::center},
                                            .offset = {-4.f, 0.f},
                                        })
                                        .build(uiCtx.get_layout());

                                const ui::color barCol =
                                    hovMenu ? uiCtx.get_theme().text : ui::color{0.72f, 0.74f, 0.78f, 1.f};
                                for (u32 b = 0; b < 3; ++b)
                                {
                                    auto bar = ui::container_builder{}
                                                   .width(ui::fixed_size(12.f))
                                                   .height(ui::fixed_size(2.f))
                                                   .background_color(barCol)
                                                   .corner_radius(1.f)
                                                   .build(uiCtx.get_layout());
                                }
                            }

                            if (uiCtx.was_clicked(menuBtnId))
                            {
                                ui::open_popup(uiCtx, menuPopupId);
                            }

                            if (ui::begin_popup_anchored(uiCtx,
                                    menuPopupId,
                                    menuBtnId,
                                    ui::alignment::bottom_right(),
                                    ui::alignment::top_right(),
                                    {0.f, 2.f}))
                            {
                                if (ui::menu_item(uiCtx, uiCtx.make_id("reset"), "Reset"_hsv))
                                {
                                    if (undoStack && undoCtx)
                                    {
                                        undoStack->push_and_execute<reset_component_command>(
                                            string_builder{}.format("Reset {}", desc.type.name).view(),
                                            *undoCtx,
                                            e,
                                            type);
                                    }
                                    else
                                    {
                                        auto& typeDesc =
                                            entityRegistry->get_type_registry().get_component_type_desc(type);
                                        byte* ptr{};
                                        entityRegistry->get(e, {&type, 1}, {&ptr, 1});
                                        typeDesc.destroy(ptr, 1);
                                        typeDesc.create(ptr, 1);
                                        entityRegistry->notify(e);
                                    }
                                    ui::close_popup(uiCtx, menuPopupId);
                                }

                                if (ui::menu_item(uiCtx, uiCtx.make_id("delete"), "Delete"_hsv))
                                {
                                    if (undoStack && undoCtx)
                                    {
                                        undoStack->push_and_execute<remove_component_command>(
                                            string_builder{}.format("Remove {}", desc.type.name).view(),
                                            *undoCtx,
                                            e,
                                            type);
                                    }
                                    else
                                    {
                                        ecs::component_and_tag_sets types{};
                                        types.components.add(type);
                                        entityRegistry->remove(e, types);
                                    }
                                    wasDeleted = true;
                                    ui::close_popup(uiCtx, menuPopupId);
                                }

                                ui::end_popup(uiCtx);
                            }

                            if (uiCtx.is_tree_open(hdrId) && !wasDeleted)
                            {
                                if (auto* const propertyTree = m_propertyRegistry->try_get(desc.type))
                                {
                                    auto* const data = entityRegistry->try_get(e, type);
                                    m_ctx->inspector.set_current_target(e, type);
                                    bool modified = m_ctx->inspector.build_property_table(*propertyTree, data);

                                    const inspector_extension_context extCtx{
                                        .ui = uiCtx,
                                        .services = ctx.services,
                                        .entity = e,
                                        .data = data,
                                    };

                                    for (const auto& ext : m_ctx->extensions)
                                    {
                                        if (ext.componentType == desc.type && ext.draw)
                                        {
                                            modified |= ext.draw(extCtx);
                                        }
                                    }

                                    if (modified)
                                    {
                                        entityRegistry->notify(e);
                                    }
                                }
                            }

                            uiCtx.pop_id();
                        }

                        break;
                    }
                }

                m_ctx->inspector.end();
                property_table::set_ui_context(nullptr);
            }

            shell->end_panel();
        }

        if (!open)
        {
            shell->remove_panel("inspector"_hsv);
        }

        return open;
    }
}
