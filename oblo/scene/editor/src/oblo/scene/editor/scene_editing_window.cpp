#include <oblo/scene/editor/scene_editing_window.hpp>

#include <oblo/asset/any_asset.hpp>
#include <oblo/asset/asset_registry.hpp>
#include <oblo/core/debug.hpp>
#include <oblo/core/formatters/uuid_formatter.hpp>
#include <oblo/core/time/clock.hpp>
#include <oblo/core/unreachable.hpp>
#include <oblo/ecs/systems/system_graph_usages.hpp>
#include <oblo/editor/service_context.hpp>
#include <oblo/editor/services/update_dispatcher.hpp>
#include <oblo/editor/ui/constants.hpp>
#include <oblo/editor/ui/editor_theme.hpp>
#include <oblo/editor/ui/ui_shell.hpp>
#include <oblo/editor/window_manager.hpp>
#include <oblo/editor/window_update_context.hpp>
#include <oblo/editor/windows/command_palette_window.hpp>
#include <oblo/editor/windows/inspector.hpp>
#include <oblo/editor/windows/scene_hierarchy.hpp>
#include <oblo/editor/windows/viewport.hpp>
#include <oblo/log/log.hpp>
#include <oblo/modules/module_manager.hpp>
#include <oblo/reflection/reflection_module.hpp>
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
        bool create_world(runtime& world,
            const property_registry& propertyRegistry,
            const resource_registry& resourceRegistry,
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

        m_updateSubscriptions = ctx.services.find<update_subscriptions>();
        OBLO_ASSERT(m_updateSubscriptions);

        if (!m_propertyRegistry || !m_resourceRegistry || !m_updateSubscriptions)
        {
            return false;
        }

        m_subscription = m_updateSubscriptions->subscribe(
            [this]()
            {
                const auto now = clock::now();

                const auto dt = now - m_lastFrameTime;

                m_editorWorld.set_time_stats({.dt = dt});
                m_scene.update({.dt = dt});

                m_lastFrameTime = now;
            });

        if (!create_world(m_scene, *m_propertyRegistry, *m_resourceRegistry, make_system_usages(m_editorMode)))
        {
            return false;
        }

        m_editorWorld.switch_world(m_scene.get_entity_registry(), m_scene.get_service_registry());

        auto* const registry = ctx.services.get_local_registry();
        OBLO_ASSERT(registry);

        registry->add<editor_world>().externally_owned(&m_editorWorld);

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

        const bool ctrlDown = uiCtx.key_down(keyboard_key::left_ctrl) || uiCtx.key_down(keyboard_key::right_ctrl);
        if (!uiCtx.want_capture_keyboard() && ctrlDown && uiCtx.key_pressed_this_frame(keyboard_key::p))
        {
            ctx.windowManager.create_child_window<command_palette_window>(ctx.windowHandle,
                window_flags::unique_sibling,
                {});
        }

        constexpr f32 height = 28.f;
        const ui::layout_id saveId = uiCtx.make_id("tb_save");
        const ui::layout_id playId = uiCtx.make_id("tb_play");
        const ui::layout_id stopId = uiCtx.make_id("tb_stop");

        const bool saveDisabled = m_assetId.is_nil();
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
                               .zIndex = 5.f,
                               .ignoreParentClip = true,
                               .anchorToViewport = true,
                           })
                           .build(uiCtx.get_layout());

            auto makeBtn = [&](ui::layout_id id, bool disabled)
            {
                const bool hov = !disabled && uiCtx.is_hovered(id);
                auto btn = ui::container_builder{}
                               .id(id)
                               .width(ui::fixed_size(26.f))
                               .height(ui::fixed_size(22.f))
                               .background_color(hov ? t.frameBgHovered : ui::color{0.f, 0.f, 0.f, 0.f})
                               .corner_radius(3.f)
                               .build(uiCtx.get_layout());
            };

            makeBtn(saveId, saveDisabled);

            {
                auto sep = ui::container_builder{}
                               .width(ui::fixed_size(1.f))
                               .height(ui::fixed_size(16.f))
                               .background_color(t.border)
                               .build(uiCtx.get_layout());
            }

            makeBtn(playId, playDisabled);
            makeBtn(stopId, stopDisabled);

            const ui::color disabledCol{0.38f, 0.38f, 0.42f, 1.f};
            ui::rect r{};

            if (uiCtx.get_last_frame_rect(saveId, r))
            {
                const ui::color c = saveDisabled ? disabledCol : t.text;
                const vec2 p{r.x + 7.f, r.y + 5.f};
                const f32 s = 12.f;
                uiCtx.draw_line(p, {p.x + s - 3.f, p.y}, c, 1.3f);
                uiCtx.draw_line({p.x + s - 3.f, p.y}, {p.x + s, p.y + 3.f}, c, 1.3f);
                uiCtx.draw_line({p.x + s, p.y + 3.f}, {p.x + s, p.y + s}, c, 1.3f);
                uiCtx.draw_line({p.x + s, p.y + s}, {p.x, p.y + s}, c, 1.3f);
                uiCtx.draw_line({p.x, p.y + s}, p, c, 1.3f);
                uiCtx.draw_line({p.x + 3.f, p.y + s}, {p.x + 3.f, p.y + 7.f}, c, 1.2f);
                uiCtx.draw_line({p.x + 3.f, p.y + 7.f}, {p.x + s - 3.f, p.y + 7.f}, c, 1.2f);
                uiCtx.draw_line({p.x + s - 3.f, p.y + 7.f}, {p.x + s - 3.f, p.y + s}, c, 1.2f);
            }

            if (uiCtx.get_last_frame_rect(playId, r))
            {
                const ui::color c = playDisabled ? disabledCol : g_editorTheme.play;
                uiCtx.draw_triangle({r.x + 9.f, r.y + 5.f},
                    {r.x + 19.f, r.y + r.height * 0.5f},
                    {r.x + 9.f, r.y + r.height - 5.f},
                    c);
            }

            if (uiCtx.get_last_frame_rect(stopId, r))
            {
                const ui::color c = stopDisabled ? disabledCol : g_editorTheme.stop;
                ui::draw_command sq{};
                sq.kind = ui::draw_command_kind::rect;
                sq.fill = c;
                sq.rect.bounds = {r.x + 8.f, r.y + 6.f, 10.f, 10.f};
                sq.rect.cornerRadius = vec4::splat(1.5f);
                uiCtx.add_draw_command(sq);
            }
        }

        if (!saveDisabled && uiCtx.was_clicked(saveId))
        {
            auto* const assetRegistry = ctx.services.find<asset_registry>();
            if (!assetRegistry || !save_scene(*assetRegistry))
            {
                log::error("Failed to save asset {}", m_assetId);
            }
        }

        if (!playDisabled && uiCtx.was_clicked(playId))
        {
            start_simulation();
        }

        if (!stopDisabled && uiCtx.was_clicked(stopId))
        {
            stop_simulation();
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

        if (!copy_current_from(*sceneAsset, newMode))
        {
            return "Failed to deserialize scene into the world for loading"_err;
        }

        m_assetId = assetId;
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
        m_editorWorld.detach_world();

        runtime newScene;

        // Try to create the world first, so we keep the current around in case it fails
        if (!create_world(newScene, *m_propertyRegistry, *m_resourceRegistry, make_system_usages(newMode)))
        {
            return "Failed to initialize scene world"_err;
        }

        // Now we can replace it
        m_scene.shutdown();
        m_scene = std::move(newScene);

        // This lets the viewports know they have to detach and recreate their entities
        m_editorWorld.switch_world(m_scene.get_entity_registry(), m_scene.get_service_registry());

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
        if (!copy_current_from(m_sceneBackup, editor_mode::editing))
        {
            log::error("Failed to serialize scene back");
        }

        m_editorMode = editor_mode::editing;
    }
}