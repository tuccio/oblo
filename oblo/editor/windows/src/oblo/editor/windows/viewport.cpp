#include <oblo/editor/windows/viewport.hpp>

#include <IconsFontAwesome6.h>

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
#include <oblo/editor/services/editor_state.hpp>
#include <oblo/editor/services/editor_world.hpp>
#include <oblo/editor/services/incremental_id_pool.hpp>
#include <oblo/editor/services/input_capture.hpp>
#include <oblo/editor/services/scene_undo.hpp>
#include <oblo/editor/services/selected_entities.hpp>
#include <oblo/editor/services/shortcut_registry.hpp>
#include <oblo/editor/services/undo_stack.hpp>
#include <oblo/editor/ui/ui_shell.hpp>
#include <oblo/editor/window_update_context.hpp>
#include <oblo/graphics/components/camera_component.hpp>
#include <oblo/graphics/components/mesh_component.hpp>
#include <oblo/graphics/components/skybox_component.hpp>
#include <oblo/graphics/components/viewport_component.hpp>
#include <oblo/input/input_queue.hpp>
#include <oblo/math/aabb.hpp>
#include <oblo/math/quaternion.hpp>
#include <oblo/math/transform.hpp>
#include <oblo/math/vec3.hpp>
#include <oblo/reflection/reflection_registry.hpp>
#include <oblo/renderer/templates/graph_templates.hpp>
#include <oblo/resource/resource_ptr.hpp>
#include <oblo/resource/resource_registry.hpp>
#include <oblo/runtime/game_ui.hpp>
#include <oblo/scene/components/children_component.hpp>
#include <oblo/scene/components/entity_hierarchy_component.hpp>
#include <oblo/scene/components/global_transform_component.hpp>
#include <oblo/scene/components/parent_component.hpp>
#include <oblo/scene/components/position_component.hpp>
#include <oblo/scene/components/rotation_component.hpp>
#include <oblo/scene/components/tags.hpp>
#include <oblo/scene/resources/entity_hierarchy.hpp>
#include <oblo/scene/resources/mesh.hpp>
#include <oblo/scene/resources/model.hpp>
#include <oblo/scene/resources/texture.hpp>
#include <oblo/scene/utility/ecs_utility.hpp>

#include <cmath>

namespace oblo::editor
{
    namespace
    {
        constexpr f32 SpawnDistance{1.f};
    }

    viewport::~viewport()
    {
        on_close();
    }

    bool viewport::init(const window_update_context& ctx)
    {
        m_editorWorld = ctx.services.find<editor_world>();
        OBLO_ASSERT(m_editorWorld);

        m_editorState = ctx.services.find<editor_state>();

        m_viewportSlot = m_editorWorld->acquire_viewport_slot();
        m_hasViewportSlot = true;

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

        auto* const shell = ctx.services.find<ui_shell>();
        if (!shell)
        {
            return open;
        }

        string_builder buffer;
        buffer.format("viewport_{}", m_viewportId);
        const hashed_string_view panelId = buffer.as<hashed_string_view>();

        if (shell->begin_panel(panelId, "Viewport", &open, ui::dock_zone::center))
        {
            buffer.clear();

            ui::context& uiCtx = shell->ui();
            const ui::theme& t = uiCtx.get_theme();
            const ui::rect panelRect = shell->current_panel_rect();
            const vec2 windowSize{max(1.f, panelRect.width), max(1.f, panelRect.height)};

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

            if (m_needsAutoFrame && m_entity && m_resources)
            {
                aabb bounds = aabb::make_invalid();
                bool hasAnyMesh = false;
                bool anyPending = false;

                for (const auto& chunk : m_entities->range<const mesh_component, const global_transform_component>())
                {
                    const auto meshes = chunk.get<const mesh_component>();
                    const auto transforms = chunk.get<const global_transform_component>();
                    for (usize i = 0; i < meshes.size(); ++i)
                    {
                        const auto& mc = meshes[i];
                        const auto& gt = transforms[i];
                        if (!mc.mesh)
                        {
                            continue;
                        }

                        resource_ptr<mesh> meshRes = m_resources->get_resource(mc.mesh);
                        if (!meshRes)
                        {
                            continue;
                        }

                        meshRes.load_start_async();
                        if (!meshRes.is_successfully_loaded())
                        {
                            if (meshRes.is_currently_loading())
                            {
                                anyPending = true;
                            }
                            continue;
                        }

                        const aabb localBounds = meshRes->get_aabb();
                        if (is_valid(localBounds))
                        {
                            const mat4& m = gt.localToWorld;
                            const vec3 corners[8] = {
                                {localBounds.min.x, localBounds.min.y, localBounds.min.z},
                                {localBounds.max.x, localBounds.min.y, localBounds.min.z},
                                {localBounds.min.x, localBounds.max.y, localBounds.min.z},
                                {localBounds.max.x, localBounds.max.y, localBounds.min.z},
                                {localBounds.min.x, localBounds.min.y, localBounds.max.z},
                                {localBounds.max.x, localBounds.min.y, localBounds.max.z},
                                {localBounds.min.x, localBounds.max.y, localBounds.max.z},
                                {localBounds.max.x, localBounds.max.y, localBounds.max.z},
                            };
                            for (const vec3& c : corners)
                            {
                                const vec4 tc = m * vec4{c.x, c.y, c.z, 1.f};
                                const vec3 wp{tc.x, tc.y, tc.z};
                                bounds = extend(bounds, aabb{.min = wp, .max = wp});
                            }
                            hasAnyMesh = true;
                        }
                    }
                }

                if (hasAnyMesh && !anyPending)
                {
                    const vec3 center = (bounds.min + bounds.max) * 0.5f;
                    const vec3 extents = (bounds.max - bounds.min) * 0.5f;
                    const f32 radius = max(1.0f, length(extents));

                    f32 fovyRad = 75.f * 3.14159265f / 180.f;
                    if (const auto* cam = m_entities->try_get<camera_component>(m_entity))
                    {
                        fovyRad = cam->fovy.value;
                    }

                    const f32 sinHalfFov = max(0.1f, std::sin(fovyRad * 0.5f));
                    const f32 distance = (radius / sinHalfFov) * 0.85f;
                    const quaternion orientation = quaternion::from_axis_angle({1.f, 0.f, 0.f}, radians{-0.35f});
                    const vec3 forward = transform(orientation, vec3{.z = -1.f});
                    const vec3 newPos = center - forward * distance;

                    m_cameraController.reset(newPos, orientation);
                    if (auto* p = m_entities->try_get<position_component>(m_entity))
                    {
                        p->value = newPos;
                    }
                    if (auto* r = m_entities->try_get<rotation_component>(m_entity))
                    {
                        r->value = orientation;
                    }

                    m_needsAutoFrame = false;
                }
            }

            if (!m_viewGraph)
            {
                m_viewGraph = m_sceneRenderer->create_scene_view(scene_view_kind::editor);
            }

            auto& v = m_entities->get<viewport_component>(m_entity);

            const f32 dpiScale = uiCtx.dpi_scale();
            v.width = max(1u, u32(windowSize.x * dpiScale));
            v.height = max(1u, u32(windowSize.y * dpiScale));
            v.graph = m_viewGraph;

            v.selection.selectedEntityCount = 0;

            if (m_selection)
            {
                const auto appendEntityAndChildren = [&](const auto& self, ecs::entity e) -> void
                {
                    if (!e || v.selection.selectedEntityCount >= MaxSelectedOutlineEntities)
                    {
                        return;
                    }

                    for (u32 i = 0; i < v.selection.selectedEntityCount; ++i)
                    {
                        if (v.selection.selectedEntityIds[i] == e.value)
                        {
                            return;
                        }
                    }

                    v.selection.selectedEntityIds[v.selection.selectedEntityCount++] = e.value;

                    if (const auto* children = m_entities->try_get<children_component>(e))
                    {
                        for (const ecs::entity child : children->children)
                        {
                            self(self, child);
                        }
                    }
                };

                for (const ecs::entity selectedEntity : m_selection->get())
                {
                    appendEntityAndChildren(appendEntityAndChildren, selectedEntity);
                }
            }

            if (auto const viewportGraph = m_viewGraph)
            {
                const bool hovered = uiCtx.is_current_container_hovered() && !uiCtx.is_any_popup_open();
                const bool hasFocus = hovered && !uiCtx.want_capture_keyboard();

                const string_view graphOutput = get_viewport_mode_graph_output(v.mode);
                OBLO_ASSERT(!graphOutput.empty());

                if (m_frameGraph)
                {
                    const auto texId = shell->add_external_image(*m_frameGraph, v.graph, graphOutput);
                    ui::draw_command imgCmd{};
                    imgCmd.kind = ui::draw_command_kind::textured_rect;
                    imgCmd.fill = {1.f, 1.f, 1.f, 1.f};
                    imgCmd.texturedRect = {
                        .bounds = panelRect,
                        .uvRect = {0.f, 0.f, 1.f, 1.f},
                        .texture = texId,
                    };
                    uiCtx.add_draw_command(imgCmd);
                }

                const bool isClicked = hovered && uiCtx.mouse_clicked_this_frame(mouse_key::left);

                bool gizmoActive = false;
                bool uiOverlayHovered = false;

                {
                    auto root = ui::panel(uiCtx,
                        uiCtx.make_id("vp_root"),
                        {
                            .backgroundColor = {0.f, 0.f, 0.f, 0.f},
                            .width = ui::percent_size(1.f),
                            .height = ui::percent_size(1.f),
                        });

                    m_gizmoHandler.set_id(m_viewportId);
                    m_gizmoHandler.set_ui_context(&uiCtx);

                    gizmo_handler::transform_commit commit{};
                    gizmoActive = m_gizmoHandler.handle(*m_resources,
                        *m_entities,
                        m_selection->get(),
                        {panelRect.x, panelRect.y},
                        windowSize,
                        m_entity,
                        &v,
                        &commit);

                    if (commit.entity)
                    {
                        if (auto* undoStack = ctx.services.find<undo_stack>())
                        {
                            if (auto* undoCtx = ctx.services.find<scene_undo_context>())
                            {
                                string_view desc = "Transform Entity";
                                switch (commit.op)
                                {
                                case gizmo_handler::operation::translation:
                                    desc = commit.isJoint ? "Move Joint" : "Move Entity";
                                    break;
                                case gizmo_handler::operation::rotation:
                                    desc = commit.isJoint ? "Rotate Joint" : "Rotate Entity";
                                    break;
                                case gizmo_handler::operation::scale:
                                    desc = commit.isJoint ? "Scale Joint" : "Scale Entity";
                                    break;
                                }

                                undoStack->push_executed<transform_command>(desc,
                                    *undoCtx,
                                    commit.entity,
                                    transform_command::trs{
                                        .position = commit.beforePosition,
                                        .rotation = commit.beforeRotation,
                                        .scale = commit.beforeScale,
                                    },
                                    transform_command::trs{
                                        .position = commit.afterPosition,
                                        .rotation = commit.afterRotation,
                                        .scale = commit.afterScale,
                                    },
                                    commit.isJoint,
                                    commit.jointIndex);
                            }
                        }
                    }

                    m_gizmoHandler.set_ui_context(nullptr);

                    // Top-left FPS counter
                    if (m_showFps)
                    {
                        const f32 dtSec = to_f32_seconds(m_editorWorld->get_time_stats().dt);
                        if (dtSec > 0.f)
                        {
                            m_fpsAccumTime += dtSec;
                            ++m_fpsAccumFrames;

                            constexpr f32 FpsUpdateInterval = 0.25f;
                            if (m_fpsAccumTime >= FpsUpdateInterval || m_smoothedFps <= 0.f)
                            {
                                const f32 avgDt = m_fpsAccumTime / f32(m_fpsAccumFrames);
                                m_smoothedFps = 1.f / avgDt;
                                m_smoothedFrameMs = avgDt * 1000.f;

                                if (m_fpsAccumTime >= FpsUpdateInterval)
                                {
                                    m_fpsAccumTime = 0.f;
                                    m_fpsAccumFrames = 0;
                                }
                            }
                        }

                        buffer.clear().format("{:.0f} FPS ({:.1f} ms)", m_smoothedFps, m_smoothedFrameMs);

                        auto fpsBox = ui::container_builder{}
                                          .id(uiCtx.make_id("vp_fps"))
                                          .direction(ui::layout_direction::left_to_right)
                                          .width(ui::fit_size())
                                          .height(ui::fixed_size(24.f))
                                          .background_color(ui::color{0.11f, 0.12f, 0.15f, 0.88f})
                                          .border_color(t.border)
                                          .border_width(1.f)
                                          .corner_radius(t.cornerRadius)
                                          .padding({8.f, 8.f, 0.f, 0.f})
                                          .align_y(ui::alignment_y::center)
                                          .floating({
                                              .anchorPoint = ui::alignment::top_left(),
                                              .selfPoint = ui::alignment::top_left(),
                                              .offset = {6.f, 6.f},
                                          })
                                          .build(uiCtx.get_layout());

                        ui::label(uiCtx, {}, hashed_string_view{buffer.view()});
                    }

                    // Top-center Play Mode capture status pill
                    if (m_editorWorld->is_playing())
                    {
                        const auto* const inputCapture = ctx.services.find<input_capture>();
                        const bool captured = inputCapture && inputCapture->is_captured();
                        if (captured)
                        {
                            const auto* const sr = ctx.services.find<shortcut_registry>();
                            const string_view ejectKey = sr ? sr->get_display(shortcuts::eject_play_mode) : "Esc";
                            buffer.clear().format("Captured - {} to eject", ejectKey);
                        }
                        else
                        {
                            buffer.clear().append("Click viewport to capture");
                        }

                        const ui::color borderCol =
                            captured ? ui::color{0.25f, 0.78f, 0.45f, 0.95f} : ui::color{0.92f, 0.65f, 0.22f, 0.95f};

                        auto capBox = ui::container_builder{}
                                          .id(uiCtx.make_id("vp_capture"))
                                          .direction(ui::layout_direction::left_to_right)
                                          .width(ui::fit_size())
                                          .height(ui::fixed_size(24.f))
                                          .background_color(ui::color{0.11f, 0.12f, 0.15f, 0.92f})
                                          .border_color(borderCol)
                                          .border_width(1.f)
                                          .corner_radius(t.cornerRadius)
                                          .padding({10.f, 10.f, 0.f, 0.f})
                                          .align_y(ui::alignment_y::center)
                                          .floating({
                                              .anchorPoint = {ui::alignment_x::center, ui::alignment_y::top},
                                              .selfPoint = {ui::alignment_x::center, ui::alignment_y::top},
                                              .offset = {0.f, 6.f},
                                          })
                                          .build(uiCtx.get_layout());

                        ui::label(uiCtx, {}, hashed_string_view{buffer.view()});
                    }

                    // Composite the game-owned ui::context overlay texture during Play Mode.
                    if (m_editorWorld->is_playing())
                    {
                        m_editorWorld->set_viewport_input_transform({
                            .origin = {panelRect.x, panelRect.y},
                            .size = {panelRect.width, panelRect.height},
                            .dpiScale = dpiScale,
                        });

                        auto* const gameUi = m_editorWorld->get_game_ui_overlay();
                        if (auto* const inputCapture = ctx.services.find<input_capture>())
                        {
                            inputCapture->set_game_wants_cursor(gameUi && gameUi->wantsCursor);
                        }

                        if (gameUi && m_frameGraph)
                        {
                            const vec2u vpRes{
                                u32(max(1.f, panelRect.width * dpiScale)),
                                u32(max(1.f, panelRect.height * dpiScale)),
                            };
                            const auto texId = shell->render_game_ui(*m_frameGraph, gameUi->ctx, vpRes);
                            if (texId)
                            {
                                ui::draw_command imgCmd{};
                                imgCmd.kind = ui::draw_command_kind::textured_rect;
                                imgCmd.fill = {1.f, 1.f, 1.f, 1.f};
                                imgCmd.texturedRect = {
                                    .bounds = panelRect,
                                    .uvRect = {0.f, 0.f, 1.f, 1.f},
                                    .texture = texId,
                                };
                                uiCtx.add_draw_command(imgCmd);
                            }
                        }
                    }

                    // Top-right viewport mode selector and settings button
                    const ui::layout_id modeBtnId = uiCtx.make_id("vp_mode_btn");
                    const ui::layout_id settingsBtnId = uiCtx.make_id("vp_settings_btn");
                    const ui::layout_id settingsPopupId = uiCtx.make_id("vp_settings_popup");
                    const bool hovMode = uiCtx.is_hovered(modeBtnId);
                    const bool openMode = uiCtx.is_popup_open(modeBtnId);
                    const bool hovSettings = uiCtx.is_hovered(settingsBtnId);
                    const bool openSettings = uiCtx.is_popup_open(settingsPopupId);
                    uiOverlayHovered = hovMode || openMode || hovSettings || openSettings;

                    {
                        auto topRightBar = ui::container_builder{}
                                               .id(uiCtx.make_id("vp_top_right"))
                                               .direction(ui::layout_direction::left_to_right)
                                               .width(ui::fit_size())
                                               .height(ui::fit_size())
                                               .gap(4.f)
                                               .floating({
                                                   .anchorPoint = ui::alignment::top_right(),
                                                   .selfPoint = ui::alignment::top_right(),
                                                   .offset = {-6.f, 6.f},
                                               })
                                               .build(uiCtx.get_layout());

                        {
                            const ui::color idleBg{0.11f, 0.12f, 0.15f, 0.88f};
                            ui::combo_box_builder modeCombo{
                                uiCtx,
                                modeBtnId,
                                hashed_string_view{string_view{m_viewportModes[usize(v.mode)]}},
                                {
                                    .idleColor = openMode ? t.frameBgHovered : idleBg,
                                    .hoverColor = t.frameBgHovered,
                                    .activeColor = t.frameBgHovered,
                                    .textColor = t.text,
                                    .borderColor = t.border,
                                    .openBorderColor = t.accent,
                                    .chevronColor = t.textDisabled,
                                    .chevronHoverColor = t.text,
                                    .borderWidth = 1.f,
                                    .popupColor = t.popupBg,
                                    .popupHoverColor = t.frameBgHovered,
                                    .popupBorderColor = t.border,
                                    .popupTextColor = t.text,
                                    .selectedItemColor = {t.accent.r, t.accent.g, t.accent.b, 0.30f},
                                    .popupBorderWidth = 1.f,
                                    .cornerRadius = t.cornerRadius,
                                    .itemGap = 2.f,
                                    .popupPadding = 4.f,
                                    .padding = {8.f, 8.f, 4.f, 4.f},
                                    .popupAnchorPoint = ui::alignment::bottom_right(),
                                    .popupSelfPoint = ui::alignment::top_right(),
                                    .popupOffset = {0.f, 2.f},
                                    .width = ui::fixed_size(128.f),
                                    .height = ui::fixed_size(24.f),
                                },
                            };

                            const ui::id_scope modeScope{uiCtx, "viewport_mode"};
                            for (usize i = 0; i < m_viewportModes.size(); ++i)
                            {
                                if (modeCombo.add_item(uiCtx.make_id(u32(i)),
                                        hashed_string_view{string_view{m_viewportModes[i]}},
                                        usize(v.mode) == i))
                                {
                                    v.mode = viewport_mode(i);
                                }
                            }
                        }

                        {
                            auto settingsBox = ui::container_builder{}
                                                   .id(settingsBtnId)
                                                   .width(ui::fixed_size(24.f))
                                                   .height(ui::fixed_size(24.f))
                                                   .background_color((hovSettings || openSettings)
                                                           ? t.frameBgHovered
                                                           : ui::color{0.11f, 0.12f, 0.15f, 0.88f})
                                                   .border_color(openSettings ? t.accent : t.border)
                                                   .border_width(1.f)
                                                   .corner_radius(t.cornerRadius)
                                                   .align(ui::alignment::center())
                                                   .build(uiCtx.get_layout());

                            ui::label(uiCtx,
                                {},
                                hashed_string_view{ICON_FA_GEAR},
                                {
                                    .textColor = (hovSettings || openSettings) ? t.text : t.textDisabled,
                                    .padding = {},
                                });
                        }
                    }

                    if (uiCtx.was_clicked(settingsBtnId))
                    {
                        if (openSettings)
                        {
                            ui::close_popup(uiCtx, settingsPopupId);
                        }
                        else
                        {
                            ui::open_popup(uiCtx, settingsPopupId);
                        }
                    }

                    if (ui::begin_popup_anchored(uiCtx,
                            settingsPopupId,
                            settingsBtnId,
                            ui::alignment::bottom_right(),
                            ui::alignment::top_right(),
                            {0.f, 2.f}))
                    {
                        const ui::id_scope settingsScope{uiCtx, "viewport_settings"};
                        if (ui::menu_item(uiCtx, uiCtx.make_id("show_fps"), "Show FPS", {}, m_showFps))
                        {
                            m_showFps = !m_showFps;
                        }

                        ui::end_popup(uiCtx);
                    }
                }

                const auto getMouseCoordinates = [panelRect, dpiScale, &uiCtx]() -> vec2
                {
                    const vec2 mp = uiCtx.mouse_position();
                    return {(mp.x - panelRect.x) * dpiScale, (mp.y - panelRect.y) * dpiScale};
                };

                switch (v.picking.state)
                {
                case picking_request::state::none:
                    if (!m_editorWorld->is_playing() && hasFocus && !gizmoActive && !uiOverlayHovered && isClicked)
                    {
                        v.picking.coordinates = getMouseCoordinates();
                        v.picking.state = picking_request::state::requested;
                    }

                    break;

                case picking_request::state::served: {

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

                        // If we select the same entity again, select the actual ancestor (if any)
                        const bool selectActualEntity =
                            entityToSelect != selectedEntity && m_selection->contains(entityToSelect);

                        if (selectActualEntity)
                        {
                            entityToSelect = selectedEntity;
                        }

                        m_selection->clear();
                        m_selection->add({&entityToSelect, 1});
                        m_selection->push_refresh_event();
                    }

                    else
                    {
                        m_selection->clear();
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

                const bool isPlaying = m_editorWorld && m_editorWorld->is_playing();
                const auto* const shortcutReg = ctx.services.find<shortcut_registry>();
                auto* const inputCapture = ctx.services.find<input_capture>();

                if (shortcutReg && shortcutReg->is_triggered(uiCtx, shortcuts::toggle_fullscreen))
                {
                    shell->dock_space().toggle_maximized_panel(ui_shell::make_panel_id(panelId));
                }

                if (isPlaying && inputCapture)
                {
                    if (inputCapture->is_captured())
                    {
                        m_cameraController.clear_bindings();
                        m_cameraController.reset_actions();
                    }
                    else if (isClicked && !uiOverlayHovered && !gizmoActive)
                    {
                        inputCapture->request_capture();
                    }
                }

                if (hasFocus)
                {
                    if (uiCtx.mouse_down_this_frame(mouse_key::right) || uiCtx.key_down(keyboard_key::left_ctrl))
                    {
                        m_cameraController.set_common_wasd_bindings();
                    }
                    else
                    {
                        m_cameraController.clear_bindings();
                        m_cameraController.reset_actions();

                        if (!gizmoActive && shortcutReg)
                        {
                            if (shortcutReg->is_triggered(uiCtx, shortcuts::gizmo_translate))
                            {
                                m_gizmoHandler.set_operation(gizmo_handler::operation::translation);
                            }
                            if (shortcutReg->is_triggered(uiCtx, shortcuts::gizmo_rotate))
                            {
                                m_gizmoHandler.set_operation(gizmo_handler::operation::rotation);
                            }
                            if (shortcutReg->is_triggered(uiCtx, shortcuts::gizmo_scale))
                            {
                                m_gizmoHandler.set_operation(gizmo_handler::operation::scale);
                            }
                            if (shortcutReg->is_triggered(uiCtx, shortcuts::frame_selected))
                            {
                                frame_selection();
                            }
                        }

                        if (!isPlaying && uiCtx.key_pressed_this_frame(keyboard_key::escape))
                        {
                            m_selection->clear();
                        }
                    }

                    const auto dt = m_editorWorld->get_time_stats().dt;

                    auto&& [p, r] = m_entities->get<position_component, rotation_component>(m_entity);

                    m_cameraController.set_screen_size(windowSize);
                    m_cameraController.process(shell->active_input_events(), dt);

                    p.value = m_cameraController.get_position();
                    r.value = m_cameraController.get_orientation();

                    m_entities->notify(m_entity);
                }

                if (uiCtx.begin_drag_drop_target(uiCtx.make_id("vp_root")))
                {
                    if (const auto artifactData =
                            uiCtx.accept_drag_drop_payload(hashed_string_view{payloads::Artifact});
                        !artifactData.empty())
                    {
                        const uuid id = payloads::unpack_artifact(artifactData.data());
                        spawn_artifact(ctx, id);
                    }
                    else if (const auto assetData = uiCtx.accept_drag_drop_payload(hashed_string_view{payloads::Asset});
                        !assetData.empty())
                    {
                        const uuid id = payloads::unpack_asset(assetData.data());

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

                                for (const uuid& artId : artifacts)
                                {
                                    if (assets->find_artifact_by_id(artId, artifactMeta))
                                    {
                                        const auto it = find(begin, end, artifactMeta.type);

                                        if (it != end)
                                        {
                                            if (const ptrdiff d = it - begin; d > currentIndex)
                                            {
                                                currentIndex = d;
                                                bestArtifactId = artId;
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
                }
            }

            shell->end_panel();
        }

        if (!open)
        {
            shell->remove_panel(panelId);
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

        const uuid activeSceneId = m_editorWorld->get_scene_id();
        if (!activeSceneId.is_nil() && m_loadedSceneId != activeSceneId)
        {
            m_loadedSceneId = activeSceneId;

            if (m_editorState)
            {
                viewport_camera_state saved{};
                if (m_editorState->try_get_viewport_camera(activeSceneId, m_viewportSlot, saved))
                {
                    m_cameraController.reset(saved.position, saved.orientation);
                    m_needsAutoFrame = false;
                }
                else
                {
                    m_needsAutoFrame = true;
                }
            }
            else
            {
                m_needsAutoFrame = true;
            }
        }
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
        if (m_hasViewportSlot && m_editorState && !m_loadedSceneId.is_nil())
        {
            m_editorState->set_viewport_camera(m_loadedSceneId,
                m_viewportSlot,
                {
                    .position = m_cameraController.get_position(),
                    .orientation = m_cameraController.get_orientation(),
                });
        }

        detach_from_world();

        if (m_hasViewportSlot && m_editorWorld)
        {
            m_editorWorld->release_viewport_slot(m_viewportSlot);
            m_hasViewportSlot = false;
        }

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

    void viewport::frame_selection()
    {
        if (!m_entities || !m_selection || !m_entity)
        {
            return;
        }

        const span selected = m_selection->get();
        if (selected.empty())
        {
            return;
        }

        aabb bounds = aabb::make_invalid();
        bool hasAnyMesh = false;
        aabb pointBounds = aabb::make_invalid();

        const auto accumulate = [&](const auto& self, ecs::entity e) -> void
        {
            if (!e || !m_entities->contains(e))
            {
                return;
            }

            if (const auto* gt = m_entities->try_get<global_transform_component>(e))
            {
                const vec3 pos{
                    gt->localToWorld.columns[3].x,
                    gt->localToWorld.columns[3].y,
                    gt->localToWorld.columns[3].z,
                };
                pointBounds = extend(pointBounds, aabb{.min = pos, .max = pos});

                if (m_resources)
                {
                    if (const auto* mc = m_entities->try_get<mesh_component>(e))
                    {
                        if (auto meshRes = m_resources->get_resource(mc->mesh);
                            meshRes && meshRes.is_successfully_loaded() && is_valid(meshRes->get_aabb()))
                        {
                            const aabb localAabb = meshRes->get_aabb();
                            const mat4& m = gt->localToWorld;
                            const vec3 corners[8] = {
                                {localAabb.min.x, localAabb.min.y, localAabb.min.z},
                                {localAabb.max.x, localAabb.min.y, localAabb.min.z},
                                {localAabb.min.x, localAabb.max.y, localAabb.min.z},
                                {localAabb.max.x, localAabb.max.y, localAabb.min.z},
                                {localAabb.min.x, localAabb.min.y, localAabb.max.z},
                                {localAabb.max.x, localAabb.min.y, localAabb.max.z},
                                {localAabb.min.x, localAabb.max.y, localAabb.max.z},
                                {localAabb.max.x, localAabb.max.y, localAabb.max.z},
                            };
                            aabb worldAabb = aabb::make_invalid();
                            for (const vec3& c : corners)
                            {
                                const vec4 tc = m * vec4{c.x, c.y, c.z, 1.f};
                                const vec3 wp{tc.x, tc.y, tc.z};
                                worldAabb = extend(worldAabb, aabb{.min = wp, .max = wp});
                            }
                            bounds = extend(bounds, worldAabb);
                            hasAnyMesh = true;
                        }
                    }
                }
            }
            else if (const auto* p = m_entities->try_get<position_component>(e))
            {
                pointBounds = extend(pointBounds, aabb{.min = p->value, .max = p->value});
            }

            if (const auto* children = m_entities->try_get<children_component>(e))
            {
                for (const ecs::entity child : children->children)
                {
                    self(self, child);
                }
            }
        };

        for (const ecs::entity e : selected)
        {
            accumulate(accumulate, e);
        }

        const aabb finalBounds = hasAnyMesh ? bounds : pointBounds;
        if (!is_valid(finalBounds))
        {
            return;
        }

        const vec3 center = (finalBounds.min + finalBounds.max) * 0.5f;
        const vec3 extents = (finalBounds.max - finalBounds.min) * 0.5f;
        const f32 radius = max(1.0f, length(extents));

        f32 fovyRad = 75.f * 3.14159265f / 180.f;
        if (const auto* cam = m_entities->try_get<camera_component>(m_entity))
        {
            fovyRad = cam->fovy.value;
        }

        const f32 sinHalfFov = max(0.1f, std::sin(fovyRad * 0.5f));
        const f32 distance = (radius / sinHalfFov) * 1.15f;

        const quaternion orientation = m_cameraController.get_orientation();
        const vec3 forward = transform(orientation, vec3{.z = -1.f});
        const vec3 newPos = center - forward * distance;

        m_cameraController.reset(newPos, orientation);

        if (auto* p = m_entities->try_get<position_component>(m_entity))
        {
            p->value = newPos;
        }
        if (auto* r = m_entities->try_get<rotation_component>(m_entity))
        {
            r->value = orientation;
        }
    }
}
