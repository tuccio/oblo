#include <oblo/scene/editor/material_editor.hpp>

#include <oblo/asset/any_asset.hpp>
#include <oblo/asset/asset_meta.hpp>
#include <oblo/asset/asset_registry.hpp>
#include <oblo/core/array_size.hpp>
#include <oblo/core/formatters/uuid_formatter.hpp>
#include <oblo/core/frame_allocator.hpp>
#include <oblo/core/service_registry.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/core/struct_apply.hpp>
#include <oblo/core/unordered_set.hpp>
#include <oblo/ecs/entity_registry.hpp>
#include <oblo/ecs/type_registry.hpp>
#include <oblo/editor/service_context.hpp>
#include <oblo/editor/services/incremental_id_pool.hpp>
#include <oblo/editor/services/undo_stack.hpp>
#include <oblo/editor/ui/artifact_picker.hpp>
#include <oblo/editor/ui/orbit_preview_viewport.hpp>
#include <oblo/editor/ui/property_table.hpp>
#include <oblo/editor/ui/ui_shell.hpp>
#include <oblo/editor/window_manager.hpp>
#include <oblo/editor/window_update_context.hpp>
#include <oblo/graphics/components/gpu_components.hpp>
#include <oblo/log/log.hpp>
#include <oblo/math/vec2.hpp>
#include <oblo/math/vec3.hpp>
#include <oblo/math/vec4.hpp>
#include <oblo/modules/module_manager.hpp>
#include <oblo/properties/property_kind.hpp>
#include <oblo/properties/serialization/data_document.hpp>
#include <oblo/renderer/data/camera_buffer.hpp>
#include <oblo/renderer/data/components.hpp>
#include <oblo/renderer/data/light_data.hpp>
#include <oblo/renderer/data/render_world.hpp>
#include <oblo/renderer/data/skybox_settings.hpp>
#include <oblo/renderer/draw/draw_registry.hpp>
#include <oblo/renderer/draw/resource_cache.hpp>
#include <oblo/renderer/graph/frame_graph.hpp>
#include <oblo/renderer/graph/frame_graph_registry.hpp>
#include <oblo/renderer/renderer.hpp>
#include <oblo/renderer/templates/graph_templates.hpp>
#include <oblo/resource/resource_ptr.hpp>
#include <oblo/resource/resource_ref.hpp>
#include <oblo/resource/resource_registry.hpp>
#include <oblo/scene/assets/traits.hpp>
#include <oblo/scene/components/global_transform_component.hpp>
#include <oblo/scene/resources/material.hpp>
#include <oblo/scene/resources/mesh.hpp>
#include <oblo/scene/resources/pbr_properties.hpp>
#include <oblo/scene/resources/texture.hpp>
#include <oblo/scene/resources/traits.hpp>

#include <IconsFontAwesome6.h>

#include <cmath>

namespace oblo::editor
{
    namespace
    {
        constexpr uuid kShaderballAssetId = "46cfa230-48d2-4c42-8f93-f2bda5873e14"_uuid;
        constexpr uuid kSkyboxAssetId = "9d968285-92f5-4f87-af29-48b8d85704f9"_uuid;

        uuid find_artifact_by_type(const asset_registry& assetRegistry, const uuid& assetId, const uuid& artifactType)
        {
            dynamic_array<uuid> artifacts;
            if (!assetRegistry.find_asset_artifacts(assetId, artifacts))
            {
                return {};
            }

            for (const uuid& id : artifacts)
            {
                artifact_meta meta{};
                if (assetRegistry.find_artifact_by_id(id, meta) && meta.type == artifactType)
                {
                    return id;
                }
            }

            return {};
        }

        gpu_material convert_material_to_gpu(
            const resource_registry& resources, resource_cache& cache, const material& m)
        {
            gpu_material out{};

            if (auto* const albedo = m.get_property(pbr::Albedo))
            {
                out.albedo = albedo->as<vec3>().value_or({});
            }
            if (auto* const metalness = m.get_property(pbr::Metalness))
            {
                out.metalness = metalness->as<f32>().value_or({});
            }
            if (auto* const roughness = m.get_property(pbr::Roughness))
            {
                out.roughness = roughness->as<f32>().value_or({});
            }
            if (auto* const emissive = m.get_property(pbr::Emissive))
            {
                out.emissive = emissive->as<vec3>().value_or({});
            }
            if (auto* const emissiveMultiplier = m.get_property(pbr::EmissiveMultiplier))
            {
                out.emissive = out.emissive * emissiveMultiplier->as<f32>().value_or(1.f);
            }
            if (auto* const albedoTexture = m.get_property(pbr::AlbedoTexture))
            {
                const auto t = albedoTexture->as<resource_ref<texture>>().value_or({});
                if (t)
                {
                    out.albedoTexture = cache.get_or_add(resources.get_resource(t));
                }
            }
            if (auto* const normalMapTexture = m.get_property(pbr::NormalMapTexture))
            {
                const auto t = normalMapTexture->as<resource_ref<texture>>().value_or({});
                if (t)
                {
                    out.normalMapTexture = cache.get_or_add(resources.get_resource(t));
                }
            }
            if (auto* const mrTexture = m.get_property(pbr::MetalnessRoughnessTexture))
            {
                const auto t = mrTexture->as<resource_ref<texture>>().value_or({});
                if (t)
                {
                    out.metalnessRoughnessTexture = cache.get_or_add(resources.get_resource(t));
                }
            }
            if (auto* const emissiveTexture = m.get_property(pbr::EmissiveTexture))
            {
                const auto t = emissiveTexture->as<resource_ref<texture>>().value_or({});
                if (t)
                {
                    out.emissiveTexture = cache.get_or_add(resources.get_resource(t));
                }
            }
            if (auto* const ior = m.get_property(pbr::IndexOfRefraction))
            {
                const f32 value = ior->as<f32>().value_or(1.5f);
                out.ior = value < 1.f ? 1.5f : value;
            }
            else
            {
                out.ior = 1.5f;
            }
            if (auto* const alphaCutoff = m.get_property(pbr::AlphaCutoff))
            {
                out.alphaCutoff = alphaCutoff->as<f32>().value_or(0.f);
            }
            if (auto* const coatWeight = m.get_property(pbr::CoatWeight))
            {
                out.coatWeight = coatWeight->as<f32>().value_or(0.f);
            }
            if (auto* const coatRoughness = m.get_property(pbr::CoatRoughness))
            {
                out.coatRoughness = coatRoughness->as<f32>().value_or(0.03f);
            }
            if (auto* const coatIOR = m.get_property(pbr::CoatIOR))
            {
                const f32 value = coatIOR->as<f32>().value_or(1.5f);
                out.coatIOR = value < 1.f ? 1.5f : value;
            }
            else
            {
                out.coatIOR = 1.5f;
            }
            if (auto* const coatDarkening = m.get_property(pbr::CoatDarkening))
            {
                out.coatDarkening = coatDarkening->as<f32>().value_or(1.f);
            }
            else
            {
                out.coatDarkening = 1.f;
            }
            if (auto* const coatColor = m.get_property(pbr::CoatColor))
            {
                out.coatColor = coatColor->as<vec3>().value_or(vec3::splat(1.f));
            }
            else
            {
                out.coatColor = vec3::splat(1.f);
            }
            if (auto* const fuzzWeight = m.get_property(pbr::FuzzWeight))
            {
                out.fuzzWeight = fuzzWeight->as<f32>().value_or(0.f);
            }
            if (auto* const fuzzColor = m.get_property(pbr::FuzzColor))
            {
                out.fuzzColor = fuzzColor->as<vec3>().value_or(vec3::splat(1.f));
            }
            else
            {
                out.fuzzColor = vec3::splat(1.f);
            }
            if (auto* const fuzzRoughness = m.get_property(pbr::FuzzRoughness))
            {
                out.fuzzRoughness = fuzzRoughness->as<f32>().value_or(0.5f);
            }
            else
            {
                out.fuzzRoughness = 0.5f;
            }
            if (auto* const thinFilmWeight = m.get_property(pbr::ThinFilmWeight))
            {
                out.thinFilmWeight = thinFilmWeight->as<f32>().value_or(0.f);
            }
            if (auto* const thinFilmThickness = m.get_property(pbr::ThinFilmThickness))
            {
                out.thinFilmThickness = thinFilmThickness->as<f32>().value_or(0.5f);
            }
            else
            {
                out.thinFilmThickness = 0.5f;
            }
            if (auto* const thinFilmIOR = m.get_property(pbr::ThinFilmIOR))
            {
                const f32 value = thinFilmIOR->as<f32>().value_or(1.5f);
                out.thinFilmIOR = value < 1.f ? 1.5f : value;
            }
            else
            {
                out.thinFilmIOR = 1.5f;
            }
            if (auto* const subsurfaceWeight = m.get_property(pbr::SubsurfaceWeight))
            {
                out.subsurfaceWeight = subsurfaceWeight->as<f32>().value_or(0.f);
            }
            if (auto* const subsurfaceColor = m.get_property(pbr::SubsurfaceColor))
            {
                out.subsurfaceColor = subsurfaceColor->as<vec3>().value_or(vec3{1.f, 0.45f, 0.3f});
            }
            else
            {
                out.subsurfaceColor = {1.f, 0.45f, 0.3f};
            }
            if (auto* const subsurfaceRadius = m.get_property(pbr::SubsurfaceRadius))
            {
                const f32 value = subsurfaceRadius->as<f32>().value_or(0.02f);
                out.subsurfaceRadius = value < 0.f ? 0.02f : value;
            }
            else
            {
                out.subsurfaceRadius = 0.02f;
            }
            if (auto* const subsurfaceThickness = m.get_property(pbr::SubsurfaceThickness))
            {
                out.subsurfaceThickness = subsurfaceThickness->as<f32>().value_or(0.5f);
            }
            else
            {
                out.subsurfaceThickness = 0.5f;
            }
            if (auto* const transmissionWeight = m.get_property(pbr::TransmissionWeight))
            {
                out.transmissionWeight = transmissionWeight->as<f32>().value_or(0.f);
            }

            return out;
        }
    }
    class material_editor_window final
    {
    public:
        material_editor_window(asset_registry& assetRegistry, uuid assetId);
        material_editor_window(const resource_registry& resourceRegistry, uuid resourceId);

        ~material_editor_window();

        bool init(const window_update_context& ctx);
        bool update(const window_update_context& ctx);

        expected<> save_asset(asset_registry& assetRegistry) const;
        expected<> save_override_patch(asset_registry& assetRegistry) const;

    private:
        asset_registry* m_assetRegistry{};
        const resource_registry* m_resourceRegistry{};
        incremental_id_pool* m_idPool{};
        u32 m_id{};
        uuid m_assetId{};
        uuid m_owningAssetId{};
        resource_ref<material> m_resourceRef{};
        any_asset m_asset;
        resource_ptr<material> m_resource;
        material m_baseMaterial;
        material m_overrideMaterial;
        unordered_set<string> m_overriddenKeys;
        dynamic_array<material_property_descriptor> m_allPbrDescs;
        std::unordered_map<hashed_string_view, material_property_descriptor, hash<hashed_string_view>> m_propertyEditor;
        unique_ptr<artifact_picker> m_artifactPicker;
        undo_stack m_undoStack;
        bool m_hasPendingEdit{};
        hashed_string_view m_pendingName{};
        material_property_type m_pendingType{};
        variant<f32, vec2, vec3, resource_ref<texture>> m_pendingBefore{};
        variant<f32, vec2, vec3, resource_ref<texture>> m_pendingAfter{};
        bool m_isResourceOnly{};
        bool m_isOverrideMode{};
        char m_filterBuf[128]{};
        u32 m_filterLen{};

        // Material preview state
        frame_graph* m_frameGraph{};
        renderer* m_renderer{};
        frame_graph_registry m_previewNodeRegistry;
        h32<frame_graph_subgraph> m_previewGraph{};
        ecs::entity_registry m_previewEntities;
        draw_registry m_previewDrawRegistry;
        frame_allocator m_previewFrameAlloc;
        ecs::entity m_previewEntity{};
        resource_ref<mesh> m_previewMeshRef{};
        resource_ptr<mesh> m_previewMeshPtr{};
        resource_ptr<texture> m_previewSkyboxPtr{};
        orbit_preview_viewport m_previewViewport;
        light_data m_previewLights[1]{};
        bool m_previewInitialized{false};
        bool m_previewFramed{false};
        bool m_previewUseSkybox{true};
        vec3 m_defaultTarget{0.f, 0.f, 0.f};
        f32 m_defaultDistance{2.4f};

        void init_preview(const window_update_context& ctx);
        void update_preview(
            const window_update_context& ctx, ui_shell& shell, ui::context& uiCtx, const material* mat, f32 height);
        void flush_pending_edit(material* mat);
        void reload_override_state();
        void mark_override_key(hashed_string_view name);
        void revert_override_key(hashed_string_view name);
        bool is_key_overridden(hashed_string_view name) const;
    };

    material_editor_window::material_editor_window(asset_registry& assetRegistry, uuid assetId) :
        m_assetRegistry{&assetRegistry}, m_assetId{assetId}, m_isResourceOnly{false}
    {
    }

    material_editor_window::material_editor_window(const resource_registry& resourceRegistry, uuid resourceId) :
        m_resourceRegistry{&resourceRegistry}, m_resourceRef{resourceId}, m_isResourceOnly{true}
    {
    }

    material_editor_window::~material_editor_window()
    {
        if (m_frameGraph && m_previewGraph)
        {
            m_frameGraph->remove(m_previewGraph);
            m_previewGraph = {};
        }

        if (m_previewInitialized)
        {
            m_previewDrawRegistry.shutdown();
            m_previewInitialized = false;
        }

        if (m_idPool)
        {
            m_idPool->release<material_editor_window>(m_id);
        }
    }

    bool material_editor_window::init(const window_update_context& ctx)
    {
        m_idPool = ctx.services.find<incremental_id_pool>();

        if (!m_idPool)
        {
            return false;
        }

        m_id = m_idPool->acquire<material_editor_window>();

        if (!m_isResourceOnly)
        {
            auto asset = m_assetRegistry->load_asset(m_assetId);

            if (!asset)
            {
                return false;
            }

            m_asset = std::move(*asset);

            if (!m_asset.is<material>())
            {
                return false;
            }
        }
        else
        {
            m_resource = m_resourceRegistry->get_resource(m_resourceRef);

            if (!m_resource)
            {
                return false;
            }

            m_resource.load_start_async();
        }

        pbr::properties pbr;

        auto addPropertyDesc = [this](const material_property_descriptor& desc)
        {
            m_propertyEditor.emplace(desc.name, desc);
            m_allPbrDescs.push_back(desc);
        };

        struct_apply([&](auto&&... descs) { (addPropertyDesc(descs), ...); }, pbr);

        auto* const assetEditors = ctx.services.find<asset_editor_manager>();
        auto* const assetRegistry = m_assetRegistry ? m_assetRegistry : ctx.services.find<asset_registry>();

        if (m_isResourceOnly && assetRegistry)
        {
            artifact_meta meta{};
            if (assetRegistry->find_artifact_by_id(m_resourceRef.id, meta))
            {
                m_assetRegistry = assetRegistry;
                m_owningAssetId = meta.assetId;
                m_isOverrideMode = true;
                reload_override_state();
            }
        }

        if (assetRegistry)
        {
            m_artifactPicker = allocate_unique<artifact_picker>(*assetRegistry, assetEditors);
        }
        else
        {
            m_artifactPicker = allocate_unique<artifact_picker>(*m_resourceRegistry, assetEditors);
        }

        init_preview(ctx);

        return true;
    }

    void material_editor_window::init_preview(const window_update_context& ctx)
    {
        m_previewNodeRegistry = create_frame_graph_registry();
        m_previewViewport.set_orbit(0.6f, 0.35f, m_defaultDistance);
        m_previewViewport.set_distance_range(0.5f, 50.f);

        m_previewLights[0] = {
            .position = {},
            .invSqrRadius = 0.f,
            .direction = normalize(vec3{-0.45f, -0.7f, -0.55f}),
            .type = gpu_light_type::directional,
            .intensity = {2.5f, 2.4f, 2.25f},
        };

        auto* const assetRegistry = m_assetRegistry ? m_assetRegistry : ctx.services.find<asset_registry>();
        auto* const resReg = m_resourceRegistry ? m_resourceRegistry : ctx.services.find<const resource_registry>();

        if (assetRegistry && resReg)
        {
            const uuid meshArtifact = find_artifact_by_type(*assetRegistry, kShaderballAssetId, resource_type<mesh>);
            if (!meshArtifact.is_nil())
            {
                m_previewMeshRef = {meshArtifact};
                m_previewMeshPtr = resReg->get_resource(m_previewMeshRef);
                if (m_previewMeshPtr)
                {
                    m_previewMeshPtr.load_start_async();
                }
            }

            const uuid skyboxArtifact = find_artifact_by_type(*assetRegistry, kSkyboxAssetId, resource_type<texture>);
            if (!skyboxArtifact.is_nil())
            {
                m_previewSkyboxPtr = resReg->get_resource(resource_ref<texture>{skyboxArtifact});
                if (m_previewSkyboxPtr)
                {
                    m_previewSkyboxPtr.load_start_async();
                }
            }
        }

        m_renderer = ctx.services.find<renderer>();
        m_frameGraph = ctx.services.find<frame_graph>();

        auto* const typeRegistry = module_manager::get().find_unique_service<const ecs::type_registry>();
        if (m_renderer && resReg && typeRegistry)
        {
            m_previewFrameAlloc.init(4u << 20, 64u << 10);
            m_previewEntities.init(typeRegistry);
            m_previewDrawRegistry.init(m_renderer->get_gpu_instance(),
                m_renderer->get_staging_buffer(),
                m_renderer->get_string_interner(),
                m_previewEntities,
                *resReg,
                m_renderer->get_instance_data_type_registry());
            m_previewInitialized = true;
        }
    }

    void material_editor_window::update_preview(
        const window_update_context& ctx, ui_shell& shell, ui::context& uiCtx, const material* mat, f32 height)
    {
        const ui::theme& t = uiCtx.get_theme();

        auto previewBox = ui::container_builder{}
                              .id(uiCtx.make_id("mat_preview_box"))
                              .direction(ui::layout_direction::top_to_bottom)
                              .width(ui::percent_size(1.f))
                              .height(ui::fixed_size(height))
                              .background_color(t.panelBg)
                              .clip_children(true)
                              .build(uiCtx.get_layout());

        const ui::rect panelRect = shell.current_panel_rect();
        const ui::rect imgRect{panelRect.x, panelRect.y, panelRect.width, height};

        if (!m_frameGraph)
        {
            m_frameGraph = ctx.services.find<frame_graph>();
        }

        if (!m_renderer)
        {
            m_renderer = ctx.services.find<renderer>();
        }

        if (!m_previewInitialized && m_renderer)
        {
            auto* const resReg = m_resourceRegistry ? m_resourceRegistry : ctx.services.find<const resource_registry>();
            auto* const typeRegistry = module_manager::get().find_unique_service<const ecs::type_registry>();
            if (resReg && typeRegistry)
            {
                m_previewFrameAlloc.init(4u << 20, 64u << 10);
                m_previewEntities.init(typeRegistry);
                m_previewDrawRegistry.init(m_renderer->get_gpu_instance(),
                    m_renderer->get_staging_buffer(),
                    m_renderer->get_string_interner(),
                    m_previewEntities,
                    *resReg,
                    m_renderer->get_instance_data_type_registry());
                m_previewInitialized = true;
            }
        }

        auto* const resReg = m_resourceRegistry ? m_resourceRegistry : ctx.services.find<const resource_registry>();
        if (!m_frameGraph || !m_renderer || !m_previewInitialized || !resReg)
        {
            ui::label(uiCtx, {}, "Preview unavailable."_hsv, {.textColor = t.textDisabled});
            return;
        }

        if (!m_previewGraph)
        {
            const auto tmpl = asset_preview::create_material_preview(m_previewNodeRegistry);
            m_previewGraph = m_frameGraph->instantiate(tmpl, "Asset Preview (Material)");
        }

        if (m_previewMeshPtr && !m_previewMeshPtr.is_nor_loaded_or_loading())
        {
            m_previewMeshPtr.load_start_async();
        }

        if (m_previewSkyboxPtr && !m_previewSkyboxPtr.is_nor_loaded_or_loading())
        {
            m_previewSkyboxPtr.load_start_async();
        }

        if (m_previewMeshPtr && m_previewMeshPtr.is_successfully_loaded())
        {
            if (!m_previewFramed)
            {
                const aabb bounds = m_previewMeshPtr->get_aabb();
                const vec3 center = (bounds.min + bounds.max) * 0.5f;
                const vec3 half = (bounds.max - bounds.min) * 0.5f;
                const f32 radius = std::sqrt(half.x * half.x + half.y * half.y + half.z * half.z);
                m_defaultTarget = center;
                m_defaultDistance = max(0.5f, radius * 1.65f);
                m_previewViewport.set_target(m_defaultTarget);
                m_previewViewport.set_distance_range(max(0.2f, radius * 0.8f), max(10.f, radius * 12.f));
                m_previewViewport.set_orbit(0.6f, 0.35f, m_defaultDistance);
                m_previewFramed = true;
            }

            if (!m_previewEntity)
            {
                const h32<draw_mesh> drawMesh = m_previewDrawRegistry.get_or_create_mesh(m_previewMeshRef);
                if (drawMesh)
                {
                    m_previewEntity = m_previewEntities.create<global_transform_component,
                        gpu_material,
                        entity_id_component,
                        draw_mesh_component,
                        draw_raytraced_tag>();

                    auto& xform = m_previewEntities.get<global_transform_component>(m_previewEntity);
                    xform.localToWorld = mat4::identity();
                    xform.lastFrameLocalToWorld = mat4::identity();
                    xform.normalMatrix = mat4::identity();

                    m_previewEntities.get<entity_id_component>(m_previewEntity).entityId = m_previewEntity;
                    m_previewEntities.get<draw_mesh_component>(m_previewEntity).mesh = drawMesh;
                }
            }
        }

        if (m_previewEntity && mat)
        {
            m_previewEntities.get<gpu_material>(m_previewEntity) =
                convert_material_to_gpu(*resReg, m_renderer->get_resource_cache(), *mat);
        }

        const hptr cmd = m_renderer->get_active_command_buffer();
        if (cmd)
        {
            m_previewDrawRegistry.flush_uploads(cmd);
        }

        m_previewFrameAlloc.restore_all();
        m_previewDrawRegistry.generate_mesh_database(m_previewFrameAlloc);
        m_previewDrawRegistry.generate_draw_calls(m_previewFrameAlloc);

        const f32 dpiScale = uiCtx.dpi_scale();
        const vec2u res{max(1u, u32(imgRect.width * dpiScale)), max(1u, u32(imgRect.height * dpiScale))};
        const camera_buffer cam = m_previewViewport.build_camera_buffer(res);
        (void) m_previewViewport.tick_dt();

        const render_world world{
            .entityRegistry = &m_previewEntities,
            .drawRegistry = &m_previewDrawRegistry,
        };

        const resource_ptr<texture> skybox = m_previewUseSkybox ? m_previewSkyboxPtr : resource_ptr<texture>{};
        const skybox_settings skySettings{.multiplier = {1.f, 1.f, 1.f}};

        m_frameGraph->set_input(m_previewGraph, asset_preview::InRenderWorld, world).assert_value();
        m_frameGraph->set_input(m_previewGraph, asset_preview::InLights, span<const light_data>{m_previewLights, 1})
            .assert_value();
        m_frameGraph->set_input(m_previewGraph, asset_preview::InSkyboxResource, skybox).assert_value();
        m_frameGraph->set_input(m_previewGraph, asset_preview::InSkyboxSettings, skySettings).assert_value();
        m_frameGraph->set_input(m_previewGraph, asset_preview::InResolution, res).assert_value();
        m_frameGraph->set_input(m_previewGraph, asset_preview::InCameraBuffer, cam).assert_value();
        m_frameGraph->set_input(m_previewGraph, asset_preview::InExposure, 1.f).assert_value();

        m_previewViewport
            .draw_graph_output(shell, uiCtx, *m_frameGraph, m_previewGraph, asset_preview::OutColor, imgRect, false);

        {
            auto overlayBar = ui::container_builder{}
                                  .id(uiCtx.make_id("mp_overlay"))
                                  .floating({
                                      .anchorPoint = ui::alignment::top_right(),
                                      .selfPoint = ui::alignment::top_right(),
                                      .offset = {-6.f, 6.f},
                                  })
                                  .direction(ui::layout_direction::left_to_right)
                                  .width(ui::fit_size())
                                  .height(ui::fit_size())
                                  .gap(4.f)
                                  .build(uiCtx.get_layout());

            if (orbit_preview_viewport::overlay_icon_button(uiCtx,
                    uiCtx.make_id("mp_skybox"),
                    hashed_string_view{ICON_FA_SUN},
                    m_previewUseSkybox))
            {
                m_previewUseSkybox = !m_previewUseSkybox;
            }

            if (orbit_preview_viewport::overlay_icon_button(uiCtx,
                    uiCtx.make_id("mp_reset"),
                    hashed_string_view{ICON_FA_ROTATE_LEFT},
                    false))
            {
                m_previewViewport.set_target(m_defaultTarget);
                m_previewViewport.set_orbit(0.6f, 0.35f, m_defaultDistance);
            }
        }
    }

    void material_editor_window::reload_override_state()
    {
        if (!m_isOverrideMode || !m_assetRegistry)
        {
            return;
        }

        m_overriddenKeys.clear();

        string_builder basePath;
        if (m_assetRegistry->get_artifact_path(m_resourceRef.id, basePath))
        {
            if (m_baseMaterial.load(basePath))
            {
                if (const auto e = m_overrideMaterial.load(basePath); !e)
                {
                    log::warn("Failed to load base material '{}' for override editing: {}",
                        m_resourceRef.id,
                        e.error().message);
                }
            }
        }

        data_document patch;
        if (m_assetRegistry->find_artifact_override(m_owningAssetId, m_resourceRef.id, patch))
        {
            if (const auto e = m_overrideMaterial.apply_patch(patch); !e)
            {
                log::warn("Failed to apply material override patch for '{}': {}", m_resourceRef.id, e.error().message);
            }

            const u32 props = patch.find_child(patch.get_root(), "properties"_hsv);
            if (props != data_node::Invalid && patch.is_object(props))
            {
                for (const u32 child : patch.children(props))
                {
                    m_overriddenKeys.emplace(patch.get_node_name(child).as<string>());
                }
            }
        }
    }

    void material_editor_window::mark_override_key(hashed_string_view name)
    {
        if (m_isOverrideMode)
        {
            m_overriddenKeys.emplace(name.as<string>());
        }
    }

    void material_editor_window::revert_override_key(hashed_string_view name)
    {
        if (!m_isOverrideMode || !m_assetRegistry)
        {
            return;
        }

        m_overriddenKeys.erase(name.as<string>());

        if (const auto e = save_override_patch(*m_assetRegistry); !e)
        {
            log::error("Failed to save material override patch for {}: {}", m_resourceRef.id, e.error().message);
        }

        reload_override_state();
    }

    bool material_editor_window::is_key_overridden(hashed_string_view name) const
    {
        return m_isOverrideMode && m_overriddenKeys.contains(name.as<string>());
    }

    bool material_editor_window::update(const window_update_context& ctx)
    {
        bool isOpen{true};
        auto* const shell = ctx.services.find<ui_shell>();
        if (!shell)
        {
            return isOpen;
        }

        string_builder builder;
        builder.format("material_editor_{}", m_id);
        const hashed_string_view panelId = builder.as<hashed_string_view>();

        if (shell->begin_panel(panelId, "Material Editor", &isOpen, ui::dock_zone::none))
        {
            const material* readOnlyMaterial{};
            material* mutableMaterial{};

            if (m_isOverrideMode)
            {
                mutableMaterial = &m_overrideMaterial;
                readOnlyMaterial = &m_overrideMaterial;
            }
            else if (m_isResourceOnly)
            {
                readOnlyMaterial = m_resource.get();

                if (!readOnlyMaterial && !m_resource.is_nor_loaded_or_loading())
                {
                    m_resource.load_start_async();
                }
            }
            else
            {
                mutableMaterial = m_asset.as<material>();
                readOnlyMaterial = mutableMaterial;
            }

            {
                ui::context& uiCtx = shell->ui();

                if (mutableMaterial && shell->current_panel_rect().contains(uiCtx.mouse_position()) &&
                    !uiCtx.want_capture_keyboard())
                {
                    const bool ctrlDown =
                        uiCtx.key_down(keyboard_key::left_ctrl) || uiCtx.key_down(keyboard_key::right_ctrl);
                    const bool shiftDown =
                        uiCtx.key_down(keyboard_key::left_shift) || uiCtx.key_down(keyboard_key::right_shift);
                    if (ctrlDown && uiCtx.key_pressed_this_frame(keyboard_key::z))
                    {
                        flush_pending_edit(mutableMaterial);
                        const bool changed = shiftDown ? m_undoStack.redo() : m_undoStack.undo();
                        if (changed && !save_asset(*m_assetRegistry))
                        {
                            log::error("Failed to save material {}", m_assetId);
                        }
                    }
                    else if (ctrlDown && uiCtx.key_pressed_this_frame(keyboard_key::y))
                    {
                        flush_pending_edit(mutableMaterial);
                        if (m_undoStack.redo() && !save_asset(*m_assetRegistry))
                        {
                            log::error("Failed to save material {}", m_assetId);
                        }
                    }
                }

                auto recordMatEdit = [&](hashed_string_view propName,
                                         material_property_type propType,
                                         variant<f32, vec2, vec3, resource_ref<texture>> before,
                                         variant<f32, vec2, vec3, resource_ref<texture>> after)
                {
                    if (m_hasPendingEdit && m_pendingName == propName)
                    {
                        m_pendingAfter = after;
                        return;
                    }
                    flush_pending_edit(mutableMaterial);
                    m_hasPendingEdit = true;
                    m_pendingName = propName;
                    m_pendingType = propType;
                    m_pendingBefore = before;
                    m_pendingAfter = after;
                    if (!uiCtx.mouse_down_this_frame(mouse_key::left))
                    {
                        flush_pending_edit(mutableMaterial);
                    }
                };

                {
                    const ui::rect panelRect = shell->current_panel_rect();
                    const f32 previewHeight = max(160.f, min(300.f, panelRect.height * 0.4f));
                    update_preview(ctx, *shell, uiCtx, readOnlyMaterial, previewHeight);

                    ui::filter_input(uiCtx,
                        uiCtx.make_id("material_filter"),
                        m_filterBuf,
                        m_filterLen,
                        u32(array_size(m_filterBuf) - 1),
                        "Filter properties..."_hsv,
                        {.width = ui::percent_size(1.f)});

                    const string_view filterView{m_filterBuf, m_filterLen};

                    auto matches_filter = [&](string_view name) -> bool
                    {
                        if (filterView.empty())
                        {
                            return true;
                        }
                        if (filterView.size() > name.size())
                        {
                            return false;
                        }
                        auto lower = [](char c) -> char { return (c >= 'A' && c <= 'Z') ? char(c + ('a' - 'A')) : c; };
                        const usize limit = name.size() - filterView.size();
                        for (usize i = 0; i <= limit; ++i)
                        {
                            bool ok = true;
                            for (usize j = 0; j < filterView.size(); ++j)
                            {
                                if (lower(name[i + j]) != lower(filterView[j]))
                                {
                                    ok = false;
                                    break;
                                }
                            }
                            if (ok)
                            {
                                return true;
                            }
                        }
                        return false;
                    };

                    auto root = ui::scroll_area(uiCtx,
                        uiCtx.make_id("mat_scroll"),
                        {
                            .backgroundColor = uiCtx.get_theme().panelBg,
                            .borderWidth = 0.f,
                            .cornerRadius = 0.f,
                            .padding = {6.f, 14.f, 6.f, 6.f},
                            .gap = 4.f,
                            .width = ui::percent_size(1.f),
                            .height = ui::percent_size(1.f),
                        });

                    property_table::set_ui_context(&uiCtx);

                    if (m_isOverrideMode && !m_overriddenKeys.empty() && m_assetRegistry)
                    {
                        if (ui::button(uiCtx, uiCtx.make_id("reset_all_overrides"), "Reset All Overrides"_hsv))
                        {
                            m_overriddenKeys.clear();
                            if (const auto e =
                                    m_assetRegistry->clear_artifact_override(m_owningAssetId, m_resourceRef.id);
                                !e)
                            {
                                log::error("Failed to clear material overrides for {}: {}",
                                    m_resourceRef.id,
                                    e.error().message);
                            }
                            reload_override_state();
                        }
                    }

                    const bool tableBegun =
                        m_isOverrideMode ? property_table::begin_with_action_column() : property_table::begin();

                    if (readOnlyMaterial && tableBegun)
                    {
                        if (!mutableMaterial)
                        {
                            uiCtx.begin_disabled();
                        }

                        bool modified = false;
                        string keyToRevert;

                        m_artifactPicker->set_window_manager(&ctx.windowManager);

                        u32 propIdx = 0;
                        auto edit_single_property = [&](const material_property& property, bool isPresent)
                        {
                            ++propIdx;
                            if (!matches_filter(property.name))
                            {
                                return;
                            }
                            const bool isOverridden = is_key_overridden(property.name);
                            builder.clear();
                            if (isOverridden)
                            {
                                builder.format("* {}", property.name);
                            }
                            else
                            {
                                builder.format("{}", property.name);
                            }
                            const cstring_view propertyName{builder};
                            const int id = int(propIdx);

                            const auto propertyIt = m_propertyEditor.find(property.name);

                            [[maybe_unused]] bool isCorrectType = false;

                            if (propertyIt != m_propertyEditor.end())
                            {
                                switch (propertyIt->second.type)
                                {
                                case material_property_type::f32: {

                                    auto r = property.as<f32>();

                                    if (r)
                                    {
                                        const f32 before = *r;
                                        if (property_table::add(id, propertyName, *r) && mutableMaterial)
                                        {
                                            modified = true;
                                            mutableMaterial->set_property<material_type_tag::none>(property.name, *r);
                                            mark_override_key(property.name);
                                            recordMatEdit(property.name, propertyIt->second.type, before, *r);
                                        }

                                        isCorrectType = true;
                                    }
                                }
                                break;

                                case material_property_type::linear_color_rgb_f32: {
                                    auto r = property.as<vec3>();

                                    if (r)
                                    {
                                        const vec3 before = *r;
                                        if (property_table::add_color(id, propertyName, *r) && mutableMaterial)
                                        {
                                            modified = true;
                                            mutableMaterial->set_property<material_type_tag::linear_color>(
                                                property.name,
                                                *r);
                                            mark_override_key(property.name);
                                            recordMatEdit(property.name, propertyIt->second.type, before, *r);
                                        }

                                        isCorrectType = true;
                                    }
                                }
                                break;

                                case material_property_type::vec2: {
                                    auto r = property.as<vec2>();

                                    if (r)
                                    {
                                        const vec2 before = *r;
                                        if (property_table::add(id, propertyName, *r) && mutableMaterial)
                                        {
                                            modified = true;
                                            mutableMaterial->set_property<material_type_tag::none>(property.name, *r);
                                            mark_override_key(property.name);
                                            recordMatEdit(property.name, propertyIt->second.type, before, *r);
                                        }

                                        isCorrectType = true;
                                    }
                                }
                                break;

                                case material_property_type::vec3: {
                                    auto r = property.as<vec3>();

                                    if (r)
                                    {
                                        const vec3 before = *r;
                                        if (property_table::add(id, propertyName, *r) && mutableMaterial)
                                        {
                                            modified = true;
                                            mutableMaterial->set_property<material_type_tag::none>(property.name, *r);
                                            mark_override_key(property.name);
                                            recordMatEdit(property.name, propertyIt->second.type, before, *r);
                                        }

                                        isCorrectType = true;
                                    }
                                }
                                break;

                                case material_property_type::texture: {
                                    auto r = property.as<resource_ref<texture>>();

                                    if (r)
                                    {
                                        const resource_ref<texture> before = *r;
                                        if (property_table::add(id,
                                                propertyName,
                                                r->id,
                                                *m_artifactPicker,
                                                resource_type<texture>) &&
                                            mutableMaterial)
                                        {
                                            modified = true;
                                            mutableMaterial->set_property<material_type_tag::none>(property.name, *r);
                                            mark_override_key(property.name);
                                            recordMatEdit(property.name, propertyIt->second.type, before, *r);
                                        }

                                        isCorrectType = true;
                                    }
                                }
                                break;

                                default:
                                    break;
                                }

                                OBLO_ASSERT(isCorrectType || !isPresent);

                                if (m_isOverrideMode &&
                                    property_table::add_action_button(id, ICON_FA_ROTATE_LEFT, isOverridden))
                                {
                                    keyToRevert = property.name.as<string>();
                                }
                            }
                        };

                        for (const auto& property : readOnlyMaterial->get_properties())
                        {
                            edit_single_property(property, true);
                        }

                        if (m_isOverrideMode)
                        {
                            for (const auto& desc : m_allPbrDescs)
                            {
                                if (readOnlyMaterial->get_property(desc.name) != nullptr)
                                {
                                    continue;
                                }

                                const material_property defaultProp{
                                    .name = desc.name,
                                    .type = desc.type,
                                    .storage = desc.defaultValue,
                                };
                                edit_single_property(defaultProp, false);
                            }
                        }

                        property_table::end();

                        if (!keyToRevert.empty())
                        {
                            revert_override_key(hashed_string_view{keyToRevert});
                        }

                        if (!mutableMaterial)
                        {
                            uiCtx.end_disabled();
                        }

                        if (m_hasPendingEdit && !uiCtx.mouse_down_this_frame(mouse_key::left))
                        {
                            flush_pending_edit(mutableMaterial);
                        }

                        if (modified)
                        {
                            if (!save_asset(*m_assetRegistry))
                            {
                                log::error("Failed to save material {}", m_assetId);
                            }
                        }
                    }

                    property_table::set_ui_context(nullptr);
                }
            }

            shell->end_panel();
        }

        if (!isOpen)
        {
            shell->remove_panel(panelId);
        }

        return isOpen;
    }

    void material_editor_window::flush_pending_edit(material* mat)
    {
        if (!m_hasPendingEdit || !mat)
        {
            m_hasPendingEdit = false;
            return;
        }

        class material_property_command final
        {
        public:
            using value_type = variant<f32, vec2, vec3, resource_ref<texture>>;

            material_property_command(material& mat,
                hashed_string_view name,
                material_property_type type,
                const value_type& before,
                const value_type& after) : m_material{mat}, m_name{name}, m_type{type}, m_before{before}, m_after{after}
            {
            }

            void execute()
            {
                apply(m_after);
            }

            void undo()
            {
                apply(m_before);
            }

        private:
            void apply(const value_type& v)
            {
                switch (m_type)
                {
                case material_property_type::f32:
                    if (v.is<f32>())
                    {
                        m_material.set_property<material_type_tag::none>(m_name, v.as<f32>());
                    }
                    break;
                case material_property_type::linear_color_rgb_f32:
                    if (v.is<vec3>())
                    {
                        m_material.set_property<material_type_tag::linear_color>(m_name, v.as<vec3>());
                    }
                    break;
                case material_property_type::vec2:
                    if (v.is<vec2>())
                    {
                        m_material.set_property<material_type_tag::none>(m_name, v.as<vec2>());
                    }
                    break;
                case material_property_type::vec3:
                    if (v.is<vec3>())
                    {
                        m_material.set_property<material_type_tag::none>(m_name, v.as<vec3>());
                    }
                    break;
                case material_property_type::texture:
                    if (v.is<resource_ref<texture>>())
                    {
                        m_material.set_property<material_type_tag::none>(m_name, v.as<resource_ref<texture>>());
                    }
                    break;
                default:
                    break;
                }
            }

        private:
            material& m_material;
            hashed_string_view m_name;
            material_property_type m_type;
            value_type m_before;
            value_type m_after;
        };

        m_undoStack.push_executed<material_property_command>(
            string_builder{}.format("Edit Material {}", m_pendingName).view(),
            *mat,
            m_pendingName,
            m_pendingType,
            m_pendingBefore,
            m_pendingAfter);

        m_hasPendingEdit = false;
        m_pendingName = {};
    }

    expected<> material_editor_window::save_asset(asset_registry& assetRegistry) const
    {
        if (m_isOverrideMode)
        {
            return save_override_patch(assetRegistry);
        }

        return assetRegistry.save_asset(m_asset, m_assetId);
    }

    expected<> material_editor_window::save_override_patch(asset_registry& assetRegistry) const
    {
        dynamic_array<hashed_string_view> keys;
        keys.reserve(m_overriddenKeys.size());
        for (const auto& k : m_overriddenKeys)
        {
            keys.emplace_back(k);
        }

        if (keys.empty())
        {
            return assetRegistry.clear_artifact_override(m_owningAssetId, m_resourceRef.id);
        }

        data_document doc;
        doc.init();
        if (const auto e = m_overrideMaterial.save_patch(doc, keys); !e)
        {
            return e;
        }

        const u32 propsNode = doc.find_child(doc.get_root(), "properties"_hsv);
        if (propsNode == data_node::Invalid || doc.children_count(propsNode) == 0)
        {
            return assetRegistry.clear_artifact_override(m_owningAssetId, m_resourceRef.id);
        }

        return assetRegistry.set_artifact_override(m_owningAssetId, m_resourceRef.id, doc);
    }

    // Material editor

    expected<> material_editor::open(
        window_manager& wm, asset_registry& assetRegistry, window_handle parent, uuid assetId)
    {
        const auto h = wm.create_child_window<material_editor_window>(parent, {}, {}, assetRegistry, assetId);

        if (!h)
        {
            return "Editor operation failed"_err;
        }

        m_editor = h;

        return no_error;
    }

    void material_editor::close(window_manager& wm)
    {
        wm.destroy_window(m_editor);
        m_editor = {};
    }

    expected<> material_editor::save(window_manager& wm, asset_registry& assetRegistry)
    {
        auto* const materialEditor = wm.try_access<material_editor_window>(m_editor);

        if (!materialEditor)
        {
            return "Editor operation failed"_err;
        }

        return materialEditor->save_asset(assetRegistry);
    }

    window_handle material_editor::get_window() const
    {
        return m_editor;
    }

    // Material viewer

    expected<> material_viewer::open(
        window_manager& wm, const resource_registry& resourceRegistry, window_handle parent, uuid resourceId)
    {
        const auto h = wm.create_child_window<material_editor_window>(parent, {}, {}, resourceRegistry, resourceId);

        if (!h)
        {
            return "Editor operation failed"_err;
        }

        m_editor = h;

        return no_error;
    }

    void material_viewer::close(window_manager& wm)
    {
        wm.destroy_window(m_editor);
        m_editor = {};
    }

    window_handle material_viewer::get_window() const
    {
        return m_editor;
    }
}