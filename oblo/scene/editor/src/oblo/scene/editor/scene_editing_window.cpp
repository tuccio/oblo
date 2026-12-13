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

#include <IconsFontAwesome6.h>

#include <imgui.h>
#include <imgui_internal.h>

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
        if (m_frameGraph)
        {
            m_uiHost.shutdown(*m_frameGraph);
        }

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

        m_frameGraph = ctx.services.find<frame_graph>();
        if (m_frameGraph)
        {
            m_uiHost.init(*m_frameGraph);
        }

        return true;
    }

    bool scene_editing_window::update(const window_update_context& ctx)
    {
        if (auto& io = ImGui::GetIO(); !io.WantTextInput && io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_P))
        {
            ctx.windowManager.create_child_window<command_palette_window>(ctx.windowHandle,
                window_flags::unique_sibling,
                {});
        }

        constexpr f32 height = 28.f;

        constexpr ImGuiWindowFlags flags =
            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings;

        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{});

        if (ImGui::BeginViewportSideBar("##scene_toolbar", nullptr, ImGuiDir_Up, height, flags))
        {
            if (m_frameGraph && m_uiHost.begin_frame(ImGui::GetIO().DeltaTime))
            {
                namespace u = ::oblo::ui;
                u::context& uiCtx = m_uiHost.ui();
                const u::theme& t = uiCtx.get_theme();

                const u::layout_id saveId = uiCtx.make_id("tb_save");
                const u::layout_id playId = uiCtx.make_id("tb_play");
                const u::layout_id stopId = uiCtx.make_id("tb_stop");

                const bool saveDisabled = m_assetId.is_nil();
                const bool playDisabled = m_editorMode != editor_mode::editing;
                const bool stopDisabled = m_editorMode == editor_mode::editing;

                {
                    auto bar = u::container_builder{}
                                   .direction(u::layout_direction::left_to_right)
                                   .width(u::percent_size(1.f))
                                   .height(u::percent_size(1.f))
                                   .background_color(t.panelBg)
                                   .padding({8.f, 8.f, 0.f, 0.f})
                                   .gap(4.f)
                                   .align_y(u::alignment_y::center)
                                   .build(uiCtx.get_layout());

                    auto makeBtn = [&](u::layout_id id, bool disabled)
                    {
                        const bool hov = !disabled && uiCtx.is_hovered(id);
                        auto btn = u::container_builder{}
                                       .id(id)
                                       .width(u::fixed_size(26.f))
                                       .height(u::fixed_size(22.f))
                                       .background_color(hov ? t.frameBgHovered : u::color{0.f, 0.f, 0.f, 0.f})
                                       .corner_radius(3.f)
                                       .build(uiCtx.get_layout());
                    };

                    makeBtn(saveId, saveDisabled);

                    {
                        auto sep = u::container_builder{}
                                       .width(u::fixed_size(1.f))
                                       .height(u::fixed_size(16.f))
                                       .background_color(t.border)
                                       .build(uiCtx.get_layout());
                    }

                    makeBtn(playId, playDisabled);
                    makeBtn(stopId, stopDisabled);
                }

                const u::color disabledCol{0.38f, 0.38f, 0.42f, 1.f};
                u::rect r{};

                // Save icon (floppy outline)
                if (uiCtx.get_last_frame_rect(saveId, r))
                {
                    const u::color c = saveDisabled ? disabledCol : t.text;
                    const vec2 p{r.x + 7.f, r.y + 5.f};
                    const f32 s = 12.f;
                    uiCtx.draw_line(p, {p.x + s - 3.f, p.y}, c, 1.3f, 5.f);
                    uiCtx.draw_line({p.x + s - 3.f, p.y}, {p.x + s, p.y + 3.f}, c, 1.3f, 5.f);
                    uiCtx.draw_line({p.x + s, p.y + 3.f}, {p.x + s, p.y + s}, c, 1.3f, 5.f);
                    uiCtx.draw_line({p.x + s, p.y + s}, {p.x, p.y + s}, c, 1.3f, 5.f);
                    uiCtx.draw_line({p.x, p.y + s}, p, c, 1.3f, 5.f);
                    uiCtx.draw_line({p.x + 3.f, p.y + s}, {p.x + 3.f, p.y + 7.f}, c, 1.2f, 5.f);
                    uiCtx.draw_line({p.x + 3.f, p.y + 7.f}, {p.x + s - 3.f, p.y + 7.f}, c, 1.2f, 5.f);
                    uiCtx.draw_line({p.x + s - 3.f, p.y + 7.f}, {p.x + s - 3.f, p.y + s}, c, 1.2f, 5.f);
                }

                // Play icon (filled green triangle)
                if (uiCtx.get_last_frame_rect(playId, r))
                {
                    const u::color c = playDisabled ? disabledCol : u::color{0.25f, 0.80f, 0.35f, 1.f};
                    const vec2 c0{r.x + 9.f, r.y + 5.f};
                    const vec2 c1{r.x + 19.f, r.y + r.height * 0.5f};
                    const vec2 c2{r.x + 9.f, r.y + r.height - 5.f};
                    uiCtx.draw_triangle(c0, c1, c2, c, 5.f);
                }

                // Stop icon (filled red square)
                if (uiCtx.get_last_frame_rect(stopId, r))
                {
                    const u::color c = stopDisabled ? disabledCol : u::color{0.85f, 0.25f, 0.25f, 1.f};
                    u::draw_command sq{};
                    sq.kind = u::draw_command_kind::rect;
                    sq.fill = c;
                    sq.rect.bounds = {r.x + 8.f, r.y + 6.f, 10.f, 10.f};
                    sq.rect.cornerRadius = vec4::splat(1.5f);
                    uiCtx.add_draw_command(sq, 5.f);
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

                m_uiHost.end_frame(*m_frameGraph);
            }
        }

        ImGui::End();

        ImGui::PopStyleVar(2);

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