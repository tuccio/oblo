#include <oblo/scene/editor/scene_editing_window.hpp>

#include <IconsFontAwesome6.h>

#include <oblo/asset/any_asset.hpp>
#include <oblo/asset/asset_registry.hpp>
#include <oblo/core/buffered_array.hpp>
#include <oblo/core/debug.hpp>
#include <oblo/core/formatters/uuid_formatter.hpp>
#include <oblo/core/time/clock.hpp>
#include <oblo/core/unreachable.hpp>
#include <oblo/ecs/systems/system_graph_usages.hpp>
#include <oblo/editor/service_context.hpp>
#include <oblo/editor/services/editor_state.hpp>
#include <oblo/editor/services/input_capture.hpp>
#include <oblo/editor/services/shortcut_registry.hpp>
#include <oblo/editor/services/update_dispatcher.hpp>
#include <oblo/editor/ui/constants.hpp>
#include <oblo/editor/ui/editor_theme.hpp>
#include <oblo/editor/ui/ui_shell.hpp>
#include <oblo/editor/window_manager.hpp>
#include <oblo/editor/window_update_context.hpp>
#include <oblo/editor/windows/command_palette_window.hpp>
#include <oblo/editor/windows/history_window.hpp>
#include <oblo/editor/windows/inspector.hpp>
#include <oblo/editor/windows/scene_hierarchy.hpp>
#include <oblo/editor/windows/viewport.hpp>
#include <oblo/log/log.hpp>
#include <oblo/modules/module_manager.hpp>
#include <oblo/reflection/reflection_module.hpp>
#include <oblo/runtime/game_ui.hpp>
#include <oblo/runtime/runtime.hpp>
#include <oblo/scene/assets/scene.hpp>
#include <oblo/scene/assets/traits.hpp>
#include <oblo/scene/resources/entity_hierarchy.hpp>
#include <oblo/scene/serialization/entity_hierarchy_serialization_context.hpp>
#include <oblo/scene/systems/usages.hpp>

namespace oblo::editor
{
    enum class scene_editing_window::editor_mode : u8
    {
        editing,
        simulating,
    };

    namespace
    {
        constexpr string_view SceneEditorStateKey{"scene_editor"};

        bool create_world(runtime& world,
            const property_registry& propertyRegistry,
            const resource_registry& resourceRegistry,
            const input_queue* inputQueue,
            ecs::system_graph_usages usages)
        {
            auto& mm = module_manager::get();

            auto* const typeRegistry = mm.find_unique_service<const ecs::type_registry>();

            if (!typeRegistry)
            {
                return false;
            }

            if (!world.init({

                    .reflectionRegistry = &propertyRegistry.get_reflection_registry(),
                    .typeRegistry = typeRegistry,
                    .propertyRegistry = &propertyRegistry,
                    .resourceRegistry = &resourceRegistry,
                    .inputQueue = inputQueue,
                    .worldBuilders = mm.find_services<ecs::world_builder>(),
                    .usages = &usages,
                }))
            {
                return false;
            }

            return true;
        }

        ecs::system_graph_usages make_system_usages(scene_editing_window::editor_mode newMode)
        {
            using editor_mode = scene_editing_window::editor_mode;

            ecs::system_graph_usages usages;

            switch (newMode)
            {
            case editor_mode::simulating:
                usages = {system_graph_usages::editor, system_graph_usages::play_mode};
                break;

            case editor_mode::editing:
                usages = {system_graph_usages::editor, system_graph_usages::no_scripts};
                break;

            default:
                unreachable();
            }

            return usages;
        }
    }

    scene_editing_window ::~scene_editing_window()
    {
        on_close();
    }

    bool scene_editing_window::init(const window_update_context& ctx)
    {
        m_propertyRegistry = ctx.services.find<const property_registry>();
        OBLO_ASSERT(m_propertyRegistry);

        m_resourceRegistry = ctx.services.find<const resource_registry>();
        OBLO_ASSERT(m_resourceRegistry);

        m_editorInputQueue = ctx.services.find<const input_queue>();
        m_inputCapture = ctx.services.find<input_capture>();

        m_updateSubscriptions = ctx.services.find<update_subscriptions>();
        OBLO_ASSERT(m_updateSubscriptions);

        m_editorState = ctx.services.find<editor_state>();
        m_windowManager = &ctx.windowManager;
        m_windowHandle = ctx.windowHandle;

        if (!m_propertyRegistry || !m_resourceRegistry || !m_updateSubscriptions)
        {
            return false;
        }

        m_subscription = m_updateSubscriptions->subscribe(
            [this]()
            {
                const auto now = clock::now();

                const auto dt = now - m_lastFrameTime;

                const auto vpTransform = m_editorWorld.get_viewport_input_transform();
                m_runtimeInputQueue.clear();
                buffered_array<input_event, 16> gameUiEvents;
                if (m_inputCapture && m_inputCapture->is_captured() && m_editorInputQueue)
                {
                    const f32 dpiScale = vpTransform.dpiScale > 0.f ? vpTransform.dpiScale : 1.f;
                    const f32 invDpi = 1.f / dpiScale;
                    const f32 originPhysX = vpTransform.origin.x * dpiScale;
                    const f32 originPhysY = vpTransform.origin.y * dpiScale;
                    for (input_event e : m_editorInputQueue->get_events())
                    {
                        input_event uiEvent = e;
                        switch (e.kind)
                        {
                        case input_event_kind::mouse_move:
                            uiEvent.mouseMove.x -= originPhysX;
                            uiEvent.mouseMove.y -= originPhysY;
                            e.mouseMove.x = e.mouseMove.x * invDpi - vpTransform.origin.x;
                            e.mouseMove.y = e.mouseMove.y * invDpi - vpTransform.origin.y;
                            break;
                        case input_event_kind::mouse_press:
                            uiEvent.mousePress.x -= originPhysX;
                            uiEvent.mousePress.y -= originPhysY;
                            e.mousePress.x = e.mousePress.x * invDpi - vpTransform.origin.x;
                            e.mousePress.y = e.mousePress.y * invDpi - vpTransform.origin.y;
                            break;
                        case input_event_kind::mouse_release:
                            uiEvent.mouseRelease.x -= originPhysX;
                            uiEvent.mouseRelease.y -= originPhysY;
                            e.mouseRelease.x = e.mouseRelease.x * invDpi - vpTransform.origin.x;
                            e.mouseRelease.y = e.mouseRelease.y * invDpi - vpTransform.origin.y;
                            break;
                        case input_event_kind::mouse_wheel:
                            uiEvent.mouseWheel.x -= originPhysX;
                            uiEvent.mouseWheel.y -= originPhysY;
                            e.mouseWheel.x = e.mouseWheel.x * invDpi - vpTransform.origin.x;
                            e.mouseWheel.y = e.mouseWheel.y * invDpi - vpTransform.origin.y;
                            break;
                        default:
                            break;
                        }
                        m_runtimeInputQueue.push(e);
                        gameUiEvents.push_back(uiEvent);
                    }
                }

                game_ui_overlay* const gameUi =
                    m_editorWorld.is_playing() ? m_editorWorld.get_game_ui_overlay() : nullptr;
                if (gameUi)
                {
                    const vec2 layoutSize{max(1.f, vpTransform.size.x), max(1.f, vpTransform.size.y)};
                    gameUi->ctx.begin_frame(gameUiEvents, dt, layoutSize, vpTransform.dpiScale);
                }

                m_editorWorld.set_time_stats({.dt = dt});
                m_scene.update({.dt = dt});

                if (gameUi)
                {
                    gameUi->ctx.end_frame();
                }

                m_lastFrameTime = now;
            });

        if (!create_world(m_scene,
                *m_propertyRegistry,
                *m_resourceRegistry,
                &m_runtimeInputQueue,
                make_system_usages(m_editorMode)))
        {
            return false;
        }

        m_editorWorld.switch_world(m_scene.get_entity_registry(), m_scene.get_service_registry());
        m_sceneUndoContext.set_world(&m_scene.get_entity_registry(),
            m_editorWorld.get_selected_entities(),
            m_propertyRegistry);

        auto* const registry = ctx.services.get_local_registry();
        OBLO_ASSERT(registry);

        registry->add<editor_world>().externally_owned(&m_editorWorld);
        registry->add<undo_stack>().externally_owned(&m_undoStack);
        registry->add<scene_undo_context>().externally_owned(&m_sceneUndoContext);

        ctx.windowManager.register_window_factory<inspector>();
        ctx.windowManager.register_window_factory<scene_hierarchy>();
        ctx.windowManager.register_window_factory<viewport>();
        ctx.windowManager.register_window_factory<history_window>();

        ctx.windowManager.create_child_window<inspector>(ctx.windowHandle);
        ctx.windowManager.create_child_window<scene_hierarchy>(ctx.windowHandle);
        ctx.windowManager.create_child_window<viewport>(ctx.windowHandle);

        m_lastFrameTime = clock::now();

        return true;
    }

    bool scene_editing_window::update(const window_update_context& ctx)
    {
        auto* const shell = ctx.services.find<ui_shell>();
        if (!shell)
        {
            return true;
        }

        ui::context& uiCtx = shell->ui();
        const ui::theme& t = uiCtx.get_theme();

        const bool canEditHistory = m_editorMode == editor_mode::editing;
        const auto* const shortcutReg = ctx.services.find<shortcut_registry>();

        if (canEditHistory && shortcutReg)
        {
            if (shortcutReg->is_triggered(uiCtx, shortcuts::undo))
            {
                m_undoStack.undo();
            }
            else if (shortcutReg->is_triggered(uiCtx, shortcuts::redo))
            {
                m_undoStack.redo();
            }
        }

        constexpr f32 height = 28.f;
        const ui::layout_id saveId = uiCtx.make_id("tb_save");
        const ui::layout_id undoId = uiCtx.make_id("tb_undo");
        const ui::layout_id redoId = uiCtx.make_id("tb_redo");
        const ui::layout_id playId = uiCtx.make_id("tb_play");
        const ui::layout_id stopId = uiCtx.make_id("tb_stop");

        const bool saveDisabled = m_assetId.is_nil();
        const bool undoDisabled = !canEditHistory || !m_undoStack.can_undo();
        const bool redoDisabled = !canEditHistory || !m_undoStack.can_redo();
        const bool playDisabled = m_editorMode != editor_mode::editing;
        const bool stopDisabled = m_editorMode == editor_mode::editing;

        {
            auto bar = ui::container_builder{}
                           .direction(ui::layout_direction::left_to_right)
                           .width(ui::fixed_size(f32(shell->get_resolution().x)))
                           .height(ui::fixed_size(height))
                           .background_color(t.panelBg)
                           .border_color(t.border)
                           .border_width(1.f)
                           .padding({8.f, 8.f, 0.f, 0.f})
                           .gap(4.f)
                           .align_y(ui::alignment_y::center)
                           .floating({
                               .anchorPoint = ui::alignment::top_left(),
                               .selfPoint = ui::alignment::top_left(),
                               .offset = {0.f, 28.f},
                               .ignoreParentClip = true,
                               .anchorToViewport = true,
                           })
                           .build(uiCtx.get_layout());

            const ui::color disabledCol{0.38f, 0.38f, 0.42f, 1.f};

            auto makeBtn = [&](ui::layout_id id, bool disabled, hashed_string_view icon, ui::color iconColor)
            {
                const bool hov = !disabled && uiCtx.is_hovered(id);
                auto btn = ui::container_builder{}
                               .id(id)
                               .width(ui::fixed_size(26.f))
                               .height(ui::fixed_size(22.f))
                               .background_color(hov ? t.frameBgHovered : ui::color{0.f, 0.f, 0.f, 0.f})
                               .corner_radius(3.f)
                               .align(ui::alignment::center())
                               .build(uiCtx.get_layout());

                ui::label(uiCtx,
                    {},
                    icon,
                    {
                        .textColor = disabled ? disabledCol : iconColor,
                        .padding = {},
                    });
            };

            makeBtn(saveId, saveDisabled, hashed_string_view{ICON_FA_FLOPPY_DISK}, t.text);

            {
                auto sep = ui::container_builder{}
                               .width(ui::fixed_size(1.f))
                               .height(ui::fixed_size(16.f))
                               .background_color(t.border)
                               .build(uiCtx.get_layout());
            }

            makeBtn(undoId, undoDisabled, hashed_string_view{ICON_FA_ROTATE_LEFT}, t.text);
            makeBtn(redoId, redoDisabled, hashed_string_view{ICON_FA_ROTATE_RIGHT}, t.text);

            {
                auto sep = ui::container_builder{}
                               .width(ui::fixed_size(1.f))
                               .height(ui::fixed_size(16.f))
                               .background_color(t.border)
                               .build(uiCtx.get_layout());
            }

            makeBtn(playId, playDisabled, hashed_string_view{ICON_FA_PLAY}, g_editorTheme.play);
            makeBtn(stopId, stopDisabled, hashed_string_view{ICON_FA_STOP}, g_editorTheme.stop);
        }

        if (!saveDisabled && uiCtx.was_clicked(saveId))
        {
            auto* const assetRegistry = ctx.services.find<asset_registry>();
            if (!assetRegistry || !save_scene(*assetRegistry))
            {
                log::error("Failed to save asset {}", m_assetId);
            }
        }

        if (!undoDisabled && uiCtx.was_clicked(undoId))
        {
            m_undoStack.undo();
        }

        if (!redoDisabled && uiCtx.was_clicked(redoId))
        {
            m_undoStack.redo();
        }

        const auto* const playShortcutReg = ctx.services.find<shortcut_registry>();
        if ((!playDisabled &&
                (uiCtx.was_clicked(playId) ||
                    (playShortcutReg && playShortcutReg->is_triggered(uiCtx, shortcuts::play_mode)))) ||
            (m_editorMode == editor_mode::editing && m_editorWorld.consume_play_request()))
        {
            start_simulation();
        }

        if ((!stopDisabled &&
                (uiCtx.was_clicked(stopId) ||
                    (playShortcutReg && playShortcutReg->is_triggered(uiCtx, shortcuts::stop_play_mode)))) ||
            (m_editorMode == editor_mode::simulating && m_editorWorld.consume_stop_request()))
        {
            stop_simulation();
        }

        m_editorWorld.set_playing(m_editorMode == editor_mode::simulating);

        if (m_editorState)
        {
            m_editorState->set_viewport_count(SceneEditorStateKey, m_editorWorld.get_active_viewport_count());
        }

        return true;
    }

    void scene_editing_window::on_close()
    {
        if (m_subscription)
        {
            m_updateSubscriptions->unsubscribe(m_subscription);
            m_subscription = {};
        }

        m_scene.shutdown();
    }

    expected<> scene_editing_window::load_scene(asset_registry& assetRegistry, const uuid& assetId)
    {
        auto anyAsset = assetRegistry.load_asset(assetId);

        if (!anyAsset)
        {
            return "Failed to load scene asset"_err;
        }

        auto* const sceneAsset = anyAsset->as<scene>();

        if (!sceneAsset)
        {
            return "Mismatching type for scene asset"_err;
        }

        m_assetId = {};

        // Keeps the current editor mode
        const auto newMode = m_editorMode;

        // Set the scene id before switching worlds so viewports can restore their camera for this scene
        m_editorWorld.set_scene_id(assetId);

        if (!copy_current_from(*sceneAsset, newMode))
        {
            m_editorWorld.set_scene_id({});
            return "Failed to deserialize scene into the world for loading"_err;
        }

        m_assetId = assetId;
        m_undoStack.clear();
        m_undoStack.mark_saved();

        if (m_editorState)
        {
            m_editorState->set_last_scene(assetId);

            if (m_windowManager && m_windowHandle)
            {
                const u32 desiredViewports = m_editorState->get_viewport_count(SceneEditorStateKey);
                while (m_editorWorld.get_active_viewport_count() < desiredViewports)
                {
                    m_windowManager->create_child_window<viewport>(m_windowHandle);
                }
            }
        }

        return no_error;
    }

    expected<> scene_editing_window::save_scene(asset_registry& assetRegistry) const
    {
        any_asset asset;
        auto& sceneAsset = asset.emplace<scene>();

        if (!copy_scene_to(sceneAsset))
        {
            return "Failed to serialize the world into scene for saving"_err;
        }

        return assetRegistry.save_asset(asset, m_assetId);
    }

    expected<> scene_editing_window::copy_current_from(const entity_hierarchy& source, editor_mode newMode)
    {
        m_sceneUndoContext.detach_world();
        m_editorWorld.detach_world();

        runtime newScene;

        // Try to create the world first, so we keep the current around in case it fails
        if (!create_world(newScene,
                *m_propertyRegistry,
                *m_resourceRegistry,
                &m_runtimeInputQueue,
                make_system_usages(newMode)))
        {
            return "Failed to initialize scene world"_err;
        }

        // Now we can replace it
        m_scene.shutdown();
        m_scene = std::move(newScene);

        // This lets the viewports know they have to detach and recreate their entities
        m_editorWorld.switch_world(m_scene.get_entity_registry(), m_scene.get_service_registry());
        m_sceneUndoContext.set_world(&m_scene.get_entity_registry(),
            m_editorWorld.get_selected_entities(),
            m_propertyRegistry);

        entity_hierarchy_serialization_context serializationCtx;

        // NOTE: Here we pass empty configs into the copy_to, thus copying transient entities and types too if present,
        // this is currently unused and possibly unnecessary, so subject to revisiting
        if (!serializationCtx.init() ||
            !source.copy_to(m_scene.get_entity_registry(), serializationCtx.get_property_registry(), {}, {}))
        {
            return "Failed to copy entity hierarchy into scene editor world"_err;
        }

        return no_error;
    }

    expected<> scene_editing_window::copy_scene_to(entity_hierarchy& destination) const
    {
        const ecs::entity_registry* source{};

        switch (m_editorMode)
        {
        case editor_mode::simulating:
            source = &m_sceneBackup.get_entity_registry();
            break;

        case editor_mode::editing:
            source = &m_scene.get_entity_registry();
            break;

        default:
            return "Ivalid scene editor state"_err;
        }

        return copy_to(*source, destination);
    }

    expected<> scene_editing_window::copy_to(const ecs::entity_registry& source, entity_hierarchy& destination)
    {
        entity_hierarchy_serialization_context serializationCtx;

        // NOTE: In this copy we ignore transient entities and types (e.g. editor entities that might be present)
        if (!serializationCtx.init() || !destination.init(serializationCtx.get_type_registry()) ||
            !destination.copy_from(source,
                serializationCtx.get_property_registry(),
                serializationCtx.make_write_config(),
                serializationCtx.make_read_config()))
        {
            return "Failed to serialize scene world into target registry"_err;
        }

        return no_error;
    }

    void scene_editing_window::start_simulation()
    {
        m_sceneBackup = {};

        if (!copy_to(m_scene.get_entity_registry(), m_sceneBackup))
        {
            log::error("Failed to start simulation due to a serialization error");
            return;
        }

        if (!copy_current_from(m_sceneBackup, editor_mode::simulating))
        {
            log::error("Failed to serialize scene back");
        }

        m_editorMode = editor_mode::simulating;
    }

    void scene_editing_window::stop_simulation()
    {
        if (m_inputCapture)
        {
            m_inputCapture->release_capture();
        }

        if (!copy_current_from(m_sceneBackup, editor_mode::editing))
        {
            log::error("Failed to serialize scene back");
        }

        m_undoStack.clear();
        m_editorMode = editor_mode::editing;
    }
}