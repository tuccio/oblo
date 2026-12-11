#include <oblo/editor/windows/viewport.hpp>

#include <oblo/app/imgui_texture.hpp>
#include <oblo/asset/asset_meta.hpp>
#include <oblo/asset/asset_registry.hpp>
#include <oblo/core/algorithm/find.hpp>
#include <oblo/core/iterator/zip_range.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/core/utility.hpp>
#include <oblo/ecs/entity_registry.hpp>
#include <oblo/ecs/type_registry.hpp>
#include <oblo/ecs/type_set.hpp>
#include <oblo/editor/data/drag_and_drop_payload.hpp>
#include <oblo/editor/service_context.hpp>
#include <oblo/editor/services/editor_world.hpp>
#include <oblo/editor/services/incremental_id_pool.hpp>
#include <oblo/editor/services/selected_entities.hpp>
#include <oblo/editor/window_update_context.hpp>
#include <oblo/graphics/components/camera_component.hpp>
#include <oblo/graphics/components/mesh_component.hpp>
#include <oblo/graphics/components/skybox_component.hpp>
#include <oblo/graphics/components/viewport_component.hpp>
#include <oblo/input/input_queue.hpp>
#include <oblo/math/quaternion.hpp>
#include <oblo/math/vec3.hpp>
#include <oblo/reflection/reflection_registry.hpp>
#include <oblo/renderer/templates/graph_templates.hpp>
#include <oblo/resource/resource_ptr.hpp>
#include <oblo/resource/resource_registry.hpp>
#include <oblo/scene/components/entity_hierarchy_component.hpp>
#include <oblo/scene/components/parent_component.hpp>
#include <oblo/scene/components/position_component.hpp>
#include <oblo/scene/components/rotation_component.hpp>
#include <oblo/scene/components/tags.hpp>
#include <oblo/scene/resources/entity_hierarchy.hpp>
#include <oblo/scene/resources/model.hpp>
#include <oblo/scene/resources/texture.hpp>
#include <oblo/scene/utility/ecs_utility.hpp>

#include <imgui.h>

namespace oblo::editor
{
    namespace
    {
        constexpr f32 SpawnDistance{1.f};
    }

    viewport::~viewport()
    {
        if (m_frameGraph)
        {
            m_uiHost.shutdown(*m_frameGraph);
        }

        on_close();
    }

    bool viewport::init(const window_update_context& ctx)
    {
        m_editorWorld = ctx.services.find<editor_world>();
        OBLO_ASSERT(m_editorWorld);

        m_editorWorld->register_world_switch_callback(
            [this]
            {
                // Detach and leave the viewport detached until next update
                detach_from_world();
            });

        m_resources = ctx.services.find<const resource_registry>();
        OBLO_ASSERT(m_resources);

        m_inputQueue = ctx.services.find<const input_queue>();
        OBLO_ASSERT(m_inputQueue);

        m_idPool = ctx.services.find<incremental_id_pool>();
        OBLO_ASSERT(m_idPool);
        m_viewportId = m_idPool->acquire<viewport>();

        auto* const reflection = ctx.services.find<const reflection::reflection_registry>();
        const auto viewportMode = reflection->find_enum<viewport_mode>();

        if (!viewportMode)
        {
            return false;
        }

        const span viewportModeNames = reflection->get_enumerator_names(viewportMode);
        const span viewportModeValues = reflection->get_enumerator_values(viewportMode);

        m_viewportModes.assign(viewportModeNames.size(), {});

        for (usize i = 0; i < viewportModeNames.size(); ++i)
        {
            std::underlying_type_t<viewport_mode> value;
            std::memcpy(&value, viewportModeValues.data() + sizeof(viewport_mode) * i, sizeof(viewport_mode));

            m_viewportModes[value] = viewportModeNames[i];
        }

        m_gizmoHandler.init();

        m_frameGraph = ctx.services.find<frame_graph>();
        if (m_frameGraph)
        {
            m_uiHost.init(*m_frameGraph);
        }

        return true;
    }

    bool viewport::update(const window_update_context& ctx)
    {
        if (!m_entities)
        {
            // When detaching from the world we leave these fields unset until next update
            attach_to_world();
        }

        bool open{true};

        string_builder buffer;

        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);

        if (ImGui::Begin(buffer.format("Viewport##{}", m_viewportId).c_str(), &open))
        {
            buffer.clear();

            const auto regionMin = ImGui::GetWindowContentRegionMin();
            const auto regionMax = ImGui::GetWindowContentRegionMax();

            const auto windowSize = ImVec2{regionMax.x - regionMin.x, regionMax.y - regionMin.y};

            if (!m_entity)
            {
                m_entity =
                    ecs_utility::create_named_physical_entity<camera_component, viewport_component, transient_tag>(
                        *m_entities,
                        buffer.format("Viewport Camera #{}", m_viewportId).view(),
                        {},
                        m_cameraController.get_position(),
                        m_cameraController.get_orientation(),
                        vec3::splat(1));

                auto& camera = m_entities->get<camera_component>(m_entity);
                camera.near = 0.01f;
                camera.far = 10000.f;
                camera.fovy = 75_deg;
            }

            if (!m_viewGraph)
            {
                m_viewGraph = m_sceneRenderer->create_scene_view(scene_view_kind::editor);
            }

            auto& v = m_entities->get<viewport_component>(m_entity);

            v.width = u32(max(1.f, windowSize.x));
            v.height = u32(max(1.f, windowSize.y));
            v.graph = m_viewGraph;

            const auto topLeft = ImGui::GetCursorPos();

            if (auto const viewportGraph = m_viewGraph)
            {
                const bool hasFocus = ImGui::IsWindowFocused(ImGuiFocusedFlags_DockHierarchy);

                const string_view graphOutput = get_viewport_mode_graph_output(v.mode);
                OBLO_ASSERT(!graphOutput.empty());

                const auto textureId = imgui::add_image(v.graph, graphOutput);
                ImGui::Image(textureId, windowSize);

                const bool isClicked = ImGui::IsItemClicked();
                const auto itemRectMin = ImGui::GetItemRectMin();
                const auto itemRectSize = ImGui::GetItemRectSize();

                bool gizmoActive = false;
                bool uiOverlayHovered = false;

                if (m_frameGraph)
                {
                    ImGui::SetCursorPos(topLeft);
                    if (m_uiHost.begin_frame(ImGui::GetIO().DeltaTime))
                    {
                        namespace u = ::oblo::ui;
                        u::context& uiCtx = m_uiHost.ui();
                        const u::theme& t = uiCtx.get_theme();

                        {
                            auto root = u::panel(uiCtx,
                                uiCtx.make_id("vp_root"),
                                {
                                    .backgroundColor = {0.f, 0.f, 0.f, 0.f},
                                    .width = u::percent_size(1.f),
                                    .height = u::percent_size(1.f),
                                });

                            m_gizmoHandler.set_id(m_viewportId);
                            m_gizmoHandler.set_ui_context(&uiCtx);

                            gizmoActive = m_gizmoHandler.handle(*m_resources,
                                *m_entities,
                                m_selection->get(),
                                {0.f, 0.f},
                                {itemRectSize.x, itemRectSize.y},
                                m_entity,
                                &v);

                            m_gizmoHandler.set_ui_context(nullptr);

                            // Top-right viewport mode selector
                            const u::layout_id modeBtnId = uiCtx.make_id("vp_mode_btn");
                            const u::layout_id modePopupId = uiCtx.make_id("vp_mode_popup");
                            const bool hovMode = uiCtx.is_hovered(modeBtnId);
                            const bool openMode = uiCtx.is_popup_open(modePopupId);
                            uiOverlayHovered = hovMode || openMode;

                            {
                                auto modeBox = u::container_builder{}
                                                   .id(modeBtnId)
                                                   .direction(u::layout_direction::left_to_right)
                                                   .width(u::fixed_size(128.f))
                                                   .height(u::fixed_size(24.f))
                                                   .background_color(
                                                       (hovMode || openMode) ? t.frameBgHovered : u::color{0.11f, 0.12f, 0.15f, 0.88f})
                                                   .border_color(openMode ? t.accent : t.border)
                                                   .border_width(1.f)
                                                   .corner_radius(t.cornerRadius)
                                                   .padding({8.f, 22.f, 0.f, 0.f})
                                                   .align_y(u::alignment_y::center)
                                                   .floating({
                                                       .anchorPoint = u::alignment::top_right(),
                                                       .selfPoint = u::alignment::top_right(),
                                                       .offset = {-6.f, 6.f},
                                                       .zIndex = 20.f,
                                                   })
                                                   .build(uiCtx.get_layout());

                                u::label(uiCtx, {}, hashed_string_view{string_view{m_viewportModes[usize(v.mode)]}});
                            }

                            {
                                u::rect btnRect{};
                                if (uiCtx.get_last_frame_rect(modeBtnId, btnRect))
                                {
                                    const vec2 center{btnRect.x + btnRect.width - 11.f, btnRect.y + btnRect.height * 0.5f};
                                    u::draw_chevron(uiCtx, center, 3.5f, true, hovMode ? t.text : t.textDisabled, 1.5f, 21.f);
                                }
                            }

                            if (uiCtx.was_clicked(modeBtnId))
                            {
                                if (openMode)
                                {
                                    u::close_popup(uiCtx, modePopupId);
                                }
                                else
                                {
                                    u::open_popup(uiCtx, modePopupId);
                                }
                            }

                            if (u::begin_popup_anchored(uiCtx,
                                    modePopupId,
                                    modeBtnId,
                                    u::alignment::bottom_right(),
                                    u::alignment::top_right(),
                                    {0.f, 2.f}))
                            {
                                for (usize i = 0; i < m_viewportModes.size(); ++i)
                                {
                                    if (u::selectable(uiCtx,
                                            uiCtx.make_id(u32(i) + 100u),
                                            hashed_string_view{string_view{m_viewportModes[i]}},
                                            usize(v.mode) == i))
                                    {
                                        v.mode = viewport_mode(i);
                                        u::close_popup(uiCtx, modePopupId);
                                    }
                                }

                                u::end_popup(uiCtx);
                            }
                        }

                        m_uiHost.end_frame(*m_frameGraph);
                    }
                }

                const auto getMouseCoordinates = [itemRectMin]() -> vec2
                {
                    const auto [mouseX, mouseY] = ImGui::GetMousePos();
                    return {mouseX - itemRectMin.x, mouseY - itemRectMin.y};
                };

                switch (v.picking.state)
                {
                case picking_request::state::none:
                    if (hasFocus && !gizmoActive && !uiOverlayHovered && isClicked)
                    {
                        v.picking.coordinates = getMouseCoordinates();
                        v.picking.state = picking_request::state::requested;
                    }

                    break;

                case picking_request::state::served: {
                    m_selection->clear();

                    if (const ecs::entity selectedEntity{v.picking.result.entityId};
                        selectedEntity && m_entities->contains(selectedEntity))
                    {
                        ecs::entity entityToSelect{selectedEntity};

                        // For entity hierarchies, select the root by default
                        // Maybe we want different behaviours to be somehow configurable though
                        if (m_entities->has<entity_hierarchy_instance_tag>(selectedEntity))
                        {
                            while (true)
                            {
                                if (m_entities->has<entity_hierarchy_component>(entityToSelect))
                                {
                                    break;
                                }

                                auto* const parent = m_entities->try_get<parent_component>(entityToSelect);

                                if (!parent || !parent->parent || !m_entities->contains(parent->parent))
                                {
                                    break;
                                }

                                entityToSelect = parent->parent;
                            }
                        }

                        m_selection->add({&entityToSelect, 1});
                        m_selection->push_refresh_event();
                    }

                    v.picking.state = picking_request::state::none;
                    break;
                }

                case picking_request::state::failed: {
                    v.picking.state = picking_request::state::none;
                    break;
                }

                default:
                    break;
                }

                if (hasFocus)
                {
                    if (ImGui::IsMouseDown(ImGuiMouseButton_Right) || ImGui::IsKeyDown(ImGuiKey_LeftCtrl))
                    {
                        m_cameraController.set_common_wasd_bindings();
                    }
                    else
                    {
                        m_cameraController.clear_bindings();
                        m_cameraController.reset_actions();

                        if (!gizmoActive)
                        {
                            if (ImGui::IsKeyPressed(ImGuiKey_W))
                            {
                                m_gizmoHandler.set_operation(gizmo_handler::operation::translation);
                            }

                            if (ImGui::IsKeyPressed(ImGuiKey_E))
                            {
                                m_gizmoHandler.set_operation(gizmo_handler::operation::rotation);
                            }

                            if (ImGui::IsKeyPressed(ImGuiKey_R))
                            {
                                m_gizmoHandler.set_operation(gizmo_handler::operation::scale);
                            }
                        }

                        if (ImGui::IsKeyPressed(ImGuiKey_Escape))
                        {
                            m_selection->clear();
                        }
                    }

                    const auto dt = m_editorWorld->get_time_stats().dt;

                    auto&& [p, r] = m_entities->get<position_component, rotation_component>(m_entity);

                    const auto [w, h] = ImGui::GetItemRectSize();
                    m_cameraController.set_screen_size({w, h});
                    m_cameraController.process(m_inputQueue->get_events(), dt);

                    p.value = m_cameraController.get_position();
                    r.value = m_cameraController.get_orientation();

                    m_entities->notify(m_entity);
                }

                if (ImGui::BeginDragDropTarget())
                {
                    if (auto* const artifactPayload = ImGui::AcceptDragDropPayload(payloads::Artifact))
                    {
                        const uuid id = payloads::unpack_artifact(artifactPayload->Data);
                        spawn_artifact(ctx, id);
                    }
                    else if (auto* const assetPayload = ImGui::AcceptDragDropPayload(payloads::Asset))
                    {
                        const uuid id = payloads::unpack_asset(assetPayload->Data);

                        artifact_meta artifactMeta;

                        if (auto* assets = ctx.services.find<asset_registry>())
                        {
                            dynamic_array<uuid> artifacts;

                            uuid bestArtifactId{};

                            if (assets->find_asset_artifacts(id, artifacts))
                            {
                                artifact_meta artifactMeta;

                                constexpr uuid spawnableArtifacts[] = {
                                    uuid{},
                                    resource_type<oblo::texture>,
                                    resource_type<oblo::model>,
                                    resource_type<oblo::entity_hierarchy>,
                                };

                                const auto begin = std::begin(spawnableArtifacts);
                                const auto end = std::end(spawnableArtifacts);

                                ptrdiff currentIndex = 0;

                                for (const uuid& id : artifacts)
                                {
                                    if (assets->find_artifact_by_id(id, artifactMeta))
                                    {
                                        const auto it = find(begin, end, artifactMeta.type);

                                        if (it != end)
                                        {
                                            if (const ptrdiff d = it - begin; d > currentIndex)
                                            {
                                                currentIndex = d;
                                                bestArtifactId = id;
                                            }
                                        }
                                    }
                                }
                            }

                            if (!bestArtifactId.is_nil())
                            {
                                spawn_artifact(ctx, bestArtifactId);
                            }
                        }
                    }

                    ImGui::EndDragDropTarget();
                }
            }
        }

        ImGui::End();

        ImGui::PopStyleVar(2);

        if (!open)
        {
            on_close();
        }

        return open;
    }

    vec3 viewport::get_spawn_location() const
    {
        if (!m_entity)
        {
            return {};
        }

        return m_entities->get<position_component>(m_entity).value +
            m_entities->get<rotation_component>(m_entity).value * vec3{.z = -SpawnDistance};
    }

    void viewport::attach_to_world()
    {
        m_entities = m_editorWorld->get_entity_registry();
        OBLO_ASSERT(m_entities);

        m_sceneRenderer = m_editorWorld->get_scene_renderer();
        OBLO_ASSERT(m_sceneRenderer);

        m_sceneRenderer->ensure_setup(*m_entities);

        m_selection = m_editorWorld->get_selected_entities();
        OBLO_ASSERT(m_selection);
    }

    void viewport::detach_from_world()
    {
        if (m_entity)
        {
            m_entities->destroy(m_entity);
            m_entity = {};
        }

        if (m_viewGraph)
        {
            m_sceneRenderer->remove_scene_view(m_viewGraph);
            m_viewGraph = {};
        }

        m_entities = {};
        m_sceneRenderer = {};
        m_selection = {};
    }

    void viewport::on_close()
    {
        detach_from_world();

        if (m_idPool)
        {
            m_idPool->release<viewport>(m_viewportId);
            m_idPool = {};
        }
    }

    void viewport::spawn_artifact(const window_update_context& ctx, uuid id)
    {
        const auto resource = m_resources->get_resource(id);

        if (const resource_ptr hierarchyRes = resource.as<entity_hierarchy>())
        {
            const auto name = hierarchyRes.get_name();

            const auto e = ecs_utility::create_named_physical_entity<entity_hierarchy_component>(*m_entities,
                name.empty() ? "New Hierarchy" : name,
                {},
                vec3{},
                quaternion::identity(),
                vec3::splat(1));

            m_entities->get<entity_hierarchy_component>(e).hierarchy = hierarchyRes.as_ref();
        }
        else if (const resource_ptr modelRes = resource.as<model>())
        {
            // TODO: This is not how we want to spawn stuff, rather create a component with a reference
            modelRes.load_sync();

            for (const auto& [mesh, material] : zip_range(modelRes->meshes, modelRes->materials))
            {
                if (const resource_ptr meshRes = m_resources->get_resource(mesh.id))
                {
                    const auto name = meshRes.get_name();

                    const auto e = ecs_utility::create_named_physical_entity<mesh_component>(*m_entities,
                        name.empty() ? "New Mesh" : name,
                        {},
                        vec3{},
                        quaternion::identity(),
                        vec3::splat(1));

                    auto& sm = m_entities->get<mesh_component>(e);
                    sm.mesh = mesh;
                    sm.material = material;

                    auto* const selected = ctx.services.find<selected_entities>();

                    if (selected)
                    {
                        selected->clear();
                        selected->add({&e, 1});
                    }
                }
            }
        }
        else if (const resource_ptr textureRes = resource.as<texture>())
        {
            const auto name = textureRes.get_name();

            const auto e = ecs_utility::create_named_physical_entity<skybox_component>(*m_entities,
                name.empty() ? "New Skybox" : name,
                {},
                vec3{},
                quaternion::identity(),
                vec3::splat(1));

            auto& sm = m_entities->get<skybox_component>(e);
            sm.texture = textureRes.as_ref();
            sm.multiplier = 1.f;
            sm.tint = vec3::splat(1.f);

            auto* const selected = ctx.services.find<selected_entities>();

            if (selected)
            {
                selected->clear();
                selected->add({&e, 1});
            }
        }
    }
}
