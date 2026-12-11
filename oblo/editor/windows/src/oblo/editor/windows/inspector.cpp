#include <oblo/editor/windows/inspector.hpp>

#include <oblo/core/string/string_builder.hpp>
#include <oblo/ecs/component_type_desc.hpp>
#include <oblo/ecs/entity_registry.hpp>
#include <oblo/editor/service_context.hpp>
#include <oblo/editor/services/component_factory.hpp>
#include <oblo/editor/services/editor_world.hpp>
#include <oblo/editor/services/selected_entities.hpp>
#include <oblo/editor/ui/artifact_picker.hpp>
#include <oblo/editor/ui/oblo_ui_host.hpp>
#include <oblo/editor/ui/property_table.hpp>
#include <oblo/editor/utility/data_inspector.hpp>
#include <oblo/editor/utility/entity_utility.hpp>
#include <oblo/editor/window_update_context.hpp>
#include <oblo/renderer/graph/frame_graph.hpp>

#include <imgui.h>

namespace oblo::editor
{
    struct inspector::data_inspector_ctx
    {
        explicit data_inspector_ctx(const reflection::reflection_registry& reflection,
            asset_registry& assetRegistry,
            asset_editor_manager* assetEditors) : picker{assetRegistry, assetEditors}
        {
            inspector.init(&reflection, &picker);
        }

        ui::artifact_picker picker;
        data_inspector inspector;
        frame_graph* frameGraph{};
        oblo_ui_host uiHost;
    };

    inspector::inspector() = default;

    inspector::~inspector()
    {
        if (m_ctx && m_ctx->frameGraph)
        {
            m_ctx->uiHost.shutdown(*m_ctx->frameGraph);
        }
    }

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

        m_ctx->frameGraph = ctx.services.find<frame_graph>();
        if (m_ctx->frameGraph)
        {
            m_ctx->uiHost.init(*m_ctx->frameGraph);
        }

        return true;
    }

    bool inspector::update(const window_update_context& ctx)
    {
        string_builder builder;
        bool open{true};

        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{});

        if (ImGui::Begin("Inspector", &open, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse))
        {
            m_ctx->picker.set_window_manager(&ctx.windowManager);

            if (m_ctx->frameGraph && m_ctx->uiHost.begin_frame(ImGui::GetIO().DeltaTime))
            {
                namespace u = ::oblo::ui;
                u::context& uiCtx = m_ctx->uiHost.ui();

                auto* const selectionService = m_editorWorld->get_selected_entities();
                const span selectedEntities = selectionService->get();
                auto* const entityRegistry = m_editorWorld->get_entity_registry();
                const auto& typeRegistry = entityRegistry->get_type_registry();

                {
                    auto root = u::panel(uiCtx,
                        uiCtx.make_id("inspector_root"),
                        {
                            .backgroundColor = uiCtx.get_theme().windowBg,
                            .cornerRadius = 0.f,
                            .padding = {8.f, 8.f, 8.f, 8.f},
                            .direction = u::layout_direction::top_to_bottom,
                            .gap = 8.f,
                            .width = u::percent_size(1.f),
                            .height = u::percent_size(1.f),
                        });

                    if (!selectedEntities.empty())
                    {
                        const u::layout_id addBtnId = uiCtx.make_id("add_comp_btn");
                        const u::layout_id addPopupId = uiCtx.make_id("add_comp_popup");

                        if (u::button(uiCtx, addBtnId, "+ Add Component"_hsv, {.width = u::percent_size(1.f)}))
                        {
                            u::open_popup(uiCtx, addPopupId);
                        }

                        u::rect btnRect{};
                        vec2 popupPos{};
                        if (uiCtx.get_last_frame_rect(addBtnId, btnRect))
                        {
                            popupPos = {btnRect.x, btnRect.y + btnRect.height + 2.f};
                        }

                        if (u::begin_popup(uiCtx, addPopupId, popupPos))
                        {
                            auto listScroll = u::scroll_area(uiCtx,
                                uiCtx.make_id("add_comp_scroll"),
                                {.width = u::fixed_size(240.f), .height = u::fixed_size(220.f)});

                            ecs::component_type type{};
                            for (const auto& component : typeRegistry.get_component_types())
                            {
                                ++type.value;
                                builder.clear().append(component.type.name);
                                if (u::selectable(uiCtx, uiCtx.make_id(type.value), builder.as<hashed_string_view>()))
                                {
                                    for (const auto e : selectedEntities)
                                    {
                                        m_factory->add(*entityRegistry, e, type);
                                    }
                                    u::close_popup(uiCtx, addPopupId);
                                }
                            }
                            u::end_popup(uiCtx);
                        }
                    }

                    auto scroll = u::scroll_area(uiCtx,
                        uiCtx.make_id("inspector_scroll"),
                        {.width = u::percent_size(1.f), .height = u::percent_size(1.f)});

                    ui::property_table::set_ui_context(&uiCtx);
                    m_ctx->inspector.begin();

                    for (const auto e : selectedEntities)
                    {
                        if (e && entityRegistry->contains(e))
                        {
                            auto* const entityName = entity_utility::get_name_cstr(*entityRegistry, e);
                            builder.clear().format("  [Entity id: {}]", e.value);

                            const u::text_span headerSpans[] = {
                                {.text = entityName ? entityName : "Entity", .color = uiCtx.get_theme().text},
                                {.text = builder.view(), .color = uiCtx.get_theme().textDisabled},
                            };
                            u::rich_label(uiCtx, uiCtx.make_id("ent_hdr"), headerSpans);

                            const span components = entityRegistry->get_component_types(e);

                            for (const ecs::component_type type : components)
                            {
                                const auto& desc = typeRegistry.get_component_type_desc(type);
                                builder.clear().append(desc.type.name);

                                uiCtx.push_id(type.value);

                                bool wasDeleted = false;
                                const u::layout_id hdrId = uiCtx.make_id("comp_hdr");

                                u::collapsing_header(uiCtx, hdrId, builder.as<hashed_string_view>(), true);

                                const u::layout_id menuBtnId = uiCtx.make_id("comp_menu_btn");
                                const u::layout_id menuPopupId = uiCtx.make_id("comp_menu_popup");

                                {
                                    const bool hovMenu = uiCtx.is_hovered(menuBtnId);
                                    auto hamburger = u::container_builder{}
                                                         .id(menuBtnId)
                                                         .direction(u::layout_direction::top_to_bottom)
                                                         .width(u::fixed_size(22.f))
                                                         .height(u::fixed_size(20.f))
                                                         .background_color(hovMenu ? uiCtx.get_theme().frameBgHovered : u::color{0.f, 0.f, 0.f, 0.f})
                                                         .corner_radius(3.f)
                                                         .align(u::alignment::center())
                                                         .floating({
                                                             .anchorId = hdrId,
                                                             .anchorPoint = {u::alignment_x::right, u::alignment_y::center},
                                                             .selfPoint = {u::alignment_x::right, u::alignment_y::center},
                                                             .offset = {-4.f, 0.f},
                                                             .zIndex = 5.f,
                                                         })
                                                         .build(uiCtx.get_layout());

                                    const u::color barCol = hovMenu ? uiCtx.get_theme().text : uiCtx.get_theme().textDisabled;
                                    for (u32 b = 0; b < 3; ++b)
                                    {
                                        auto bar = u::container_builder{}
                                                       .width(u::fixed_size(12.f))
                                                       .height(u::fixed_size(1.5f))
                                                       .background_color(barCol)
                                                       .corner_radius(0.75f)
                                                       .build(uiCtx.get_layout());
                                        if (b < 2)
                                        {
                                            auto spacer = u::container_builder{}
                                                              .width(u::fixed_size(1.f))
                                                              .height(u::fixed_size(2.5f))
                                                              .build(uiCtx.get_layout());
                                        }
                                    }
                                }

                                if (uiCtx.was_clicked(menuBtnId))
                                {
                                    u::open_popup(uiCtx, menuPopupId);
                                }

                                u::rect menuBtnRect{};
                                vec2 menuPos{};
                                if (uiCtx.get_last_frame_rect(menuBtnId, menuBtnRect))
                                {
                                    menuPos = {max(0.f, menuBtnRect.x - 100.f), menuBtnRect.y + menuBtnRect.height + 2.f};
                                }

                                if (u::begin_popup(uiCtx, menuPopupId, menuPos))
                                {
                                    if (u::menu_item(uiCtx, uiCtx.make_id("reset"), "Reset"_hsv))
                                    {
                                        auto& typeDesc = entityRegistry->get_type_registry().get_component_type_desc(type);
                                        byte* ptr{};
                                        entityRegistry->get(e, {&type, 1}, {&ptr, 1});
                                        typeDesc.destroy(ptr, 1);
                                        typeDesc.create(ptr, 1);
                                        entityRegistry->notify(e);
                                        u::close_popup(uiCtx, menuPopupId);
                                    }

                                    if (u::menu_item(uiCtx, uiCtx.make_id("delete"), "Delete"_hsv))
                                    {
                                        ecs::component_and_tag_sets types{};
                                        types.components.add(type);
                                        entityRegistry->remove(e, types);
                                        wasDeleted = true;
                                        u::close_popup(uiCtx, menuPopupId);
                                    }

                                    u::end_popup(uiCtx);
                                }

                                if (uiCtx.is_tree_open(hdrId) && !wasDeleted)
                                {
                                    if (auto* const propertyTree = m_propertyRegistry->try_get(desc.type))
                                    {
                                        auto* const data = entityRegistry->try_get(e, type);
                                        if (m_ctx->inspector.build_property_table(*propertyTree, data))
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
                    ui::property_table::set_ui_context(nullptr);
                }

                m_ctx->uiHost.end_frame(*m_ctx->frameGraph);
            }
        }

        ImGui::End();
        ImGui::PopStyleVar();

        return open;
    }
}
