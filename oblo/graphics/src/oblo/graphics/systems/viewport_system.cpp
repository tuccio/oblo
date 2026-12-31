#include <oblo/graphics/systems/viewport_system.hpp>

#include <oblo/core/allocation_helpers.hpp>
#include <oblo/core/frame_allocator.hpp>
#include <oblo/core/iterator/zip_range.hpp>
#include <oblo/core/service_registry.hpp>
#include <oblo/core/unreachable.hpp>
#include <oblo/ecs/entity_registry.hpp>
#include <oblo/ecs/range.hpp>
#include <oblo/ecs/systems/system_update_context.hpp>
#include <oblo/ecs/type_registry.hpp>
#include <oblo/graphics/components/camera_component.hpp>
#include <oblo/graphics/components/tags.hpp>
#include <oblo/graphics/components/viewport_component.hpp>
#include <oblo/graphics/services/scene_renderer.hpp>
#include <oblo/math/vec2u.hpp>
#include <oblo/math/view_projection.hpp>
#include <oblo/renderer/data/async_download.hpp>
#include <oblo/renderer/data/camera_buffer.hpp>
#include <oblo/renderer/data/picking_configuration.hpp>
#include <oblo/renderer/data/picking_result.hpp>
#include <oblo/renderer/data/selection_configuration.hpp>
#include <oblo/renderer/data/time_buffer.hpp>
#include <oblo/renderer/data/visibility_debug_mode.hpp>
#include <oblo/renderer/graph/frame_graph.hpp>
#include <oblo/renderer/renderer.hpp>
#include <oblo/renderer/templates/graph_templates.hpp>
#include <oblo/scene/components/global_transform_component.hpp>

namespace oblo
{
    namespace
    {
        void apply_viewport_mode(frame_graph& frameGraph, h32<frame_graph_subgraph> subgraph, viewport_mode mode);
    }

    struct viewport_system::render_graph_data
    {
        bool isAlive{};
        bool hasPicking{};
        u32 width{};
        u32 height{};

        vec3 lastFramePosition;
        mat4 lastFrameViewProj;
    };

    viewport_system::viewport_system() = default;

    viewport_system::~viewport_system() = default;

    void viewport_system::first_update(const ecs::system_update_context& ctx)
    {
        m_renderer = ctx.services->find<renderer>();
        OBLO_ASSERT(m_renderer);

        m_sceneRenderer = ctx.services->find<scene_renderer>();
        OBLO_ASSERT(m_sceneRenderer);
        m_sceneRenderer->ensure_setup(*ctx.entities);

        update(ctx);
    }

    void viewport_system::update(const ecs::system_update_context& ctx)
    {
        auto& frameGraph = m_renderer->get_frame_graph();

        for (auto& renderGraphData : m_renderGraphs.values())
        {
            // Set to false to garbage collect
            renderGraphData.isAlive = false;
        }

        // Gather the entities that should never be picked, they are excluded from the picking render pass
        u32 excludedEntityCount{};
        u32 excludedEntityIds[MaxPickingExcludedEntities]{};

        for (auto&& chunk : ctx.entities->range<>().with<picking_excluded_tag>())
        {
            for (auto&& [e] : chunk.zip<ecs::entity>())
            {
                if (excludedEntityCount >= MaxPickingExcludedEntities)
                {
                    break;
                }

                excludedEntityIds[excludedEntityCount++] = e.value;
            }
        }

        for (auto&& chunk : ctx.entities->range<global_transform_component, camera_component, viewport_component>())
        {
            for (auto&& [entity, transform, camera, viewport] :
                chunk.zip<ecs::entity, global_transform_component, camera_component, viewport_component>())
            {
                if (!viewport.graph)
                {
                    continue;
                }

                auto* renderGraphData = m_renderGraphs.try_find(entity);

                bool isFirstFrame = false;

                if (!renderGraphData)
                {
                    const auto [it, ok] = m_renderGraphs.emplace(entity);
                    it->isAlive = true;
                    it->hasPicking =
                        frameGraph.get_output<async_download>(viewport.graph, main_view::OutPicking).has_value();

                    renderGraphData = &*it;

                    isFirstFrame = true;
                }
                else
                {
                    renderGraphData->isAlive = true;
                }

                const u32 renderWidth = max(viewport.width, 1u);
                const u32 renderHeight = max(viewport.height, 1u);

                frameGraph.set_input(viewport.graph, main_view::InResolution, vec2u{renderWidth, renderHeight})
                    .assert_value();

                frameGraph
                    .set_input(viewport.graph,
                        main_view::InTime,
                        time_buffer{
                            .frameIndex = m_frameIndex,
                        })
                    .assert_value();

                apply_viewport_mode(frameGraph, viewport.graph, viewport.mode);

                {
                    // TODO: Deal with errors, also transposing would be enough here most likely
                    const mat4 view = inverse(transform.localToWorld).assert_value_or(mat4::identity());

                    const f32 ratio = f32(viewport.height) / viewport.width;
                    const mat4 proj = make_perspective_matrix(camera.fovy, ratio, camera.near, camera.far);

                    const mat4 viewProj = proj * view;
                    const mat4 invViewProj = inverse(viewProj).assert_value_or(mat4::identity());
                    const mat4 invProj = inverse(proj).assert_value_or(mat4::identity());

                    const vec3 position = {
                        transform.localToWorld.columns[3].x,
                        transform.localToWorld.columns[3].y,
                        transform.localToWorld.columns[3].z,
                    };

                    const camera_buffer cameraBuffer{
                        .view = view,
                        .projection = proj,
                        .viewProjection = viewProj,
                        .invViewProjection = invViewProj,
                        .invProjection = invProj,
                        .lastFrameViewProjection = isFirstFrame ? viewProj : renderGraphData->lastFrameViewProj,
                        .frustum = make_frustum_from_inverse_view_projection(invViewProj),
                        .position = position,
                        .near = camera.near,
                        .lastFramePosition = isFirstFrame ? position : renderGraphData->lastFramePosition,
                        .far = camera.far,
                    };

                    frameGraph.set_input(viewport.graph, main_view::InCamera, cameraBuffer).assert_value();

                    renderGraphData->lastFrameViewProj = viewProj;
                    renderGraphData->lastFramePosition = position;
                }

                if (renderGraphData->hasPicking)
                {
                    picking_configuration pickingConfig{};

                    pickingConfig.excludedEntityCount = excludedEntityCount;

                    for (u32 i = 0; i < excludedEntityCount; ++i)
                    {
                        pickingConfig.excludedEntityIds[i] = excludedEntityIds[i];
                    }

                    frameGraph.set_output_state(viewport.graph, main_view::OutPicking, false);

                    switch (viewport.picking.state)
                    {
                    case picking_request::state::requested: {
                        pickingConfig = {
                            .coordinates = viewport.picking.coordinates,
                        };

                        viewport.picking.state = picking_request::state::awaiting;
                        frameGraph.set_output_state(viewport.graph, main_view::OutPicking, true);
                    }

                    break;

                    case picking_request::state::awaiting: {
                        const expected asyncDownload =
                            frameGraph.get_output<async_download>(viewport.graph, main_view::OutPicking);

                        if (!asyncDownload)
                        {
                            viewport.picking.state = picking_request::state::failed;
                        }
                        else
                        {
                            const expected downloadResult = (*asyncDownload)->try_get_result();

                            if (downloadResult)
                            {
                                const span bytes = *downloadResult;
                                std::memcpy(&viewport.picking.result,
                                    bytes.data(),
                                    min(bytes.size(), sizeof(picking_result)));
                                viewport.picking.state = picking_request::state::served;
                            }
                            else
                            {
                                switch (downloadResult.error())
                                {
                                case async_download::error::not_ready:
                                    break;
                                case async_download::error::uninitialized:
                                    viewport.picking.state = picking_request::state::failed;
                                    break;
                                case async_download::error::broken_promise:
                                    viewport.picking.state = picking_request::state::failed;
                                    break;
                                }
                            }
                        }
                    }

                    break;

                    default:
                        break;
                    }

                    frameGraph.set_input(viewport.graph, main_view::InPickingConfiguration, std::move(pickingConfig))
                        .assert_value();

                    frameGraph.set_input(viewport.graph, main_view::InSelectionConfiguration, viewport.selection)
                        .assert_value();
                }
            }
        }

        if (!m_renderGraphs.empty())
        {
            // TODO: Should implement an iterator for flat_dense_map instead, and erase using that
            auto* const elementsToRemove = allocate_n<ecs::entity>(*ctx.frameAllocator, m_renderGraphs.size());
            u32 numRemovedElements{0};

            for (auto&& [entity, renderGraphData] : zip_range(m_renderGraphs.keys(), m_renderGraphs.values()))
            {
                if (renderGraphData.isAlive)
                {
                    continue;
                }

                elementsToRemove[numRemovedElements] = entity;
                ++numRemovedElements;
            }

            for (auto e : span(elementsToRemove, numRemovedElements))
            {
                m_renderGraphs.erase(e);
            }
        }

        ++m_frameIndex;
    }

    namespace
    {
        void apply_viewport_mode(frame_graph& frameGraph, h32<frame_graph_subgraph> subgraph, viewport_mode mode)
        {
            switch (mode)
            {
            case viewport_mode::lit:
                break;

            case viewport_mode::albedo:
                frameGraph.set_input(subgraph, main_view::InDebugMode, visibility_debug_mode::albedo).assert_value();
                break;

            case viewport_mode::normal_map:
                frameGraph.set_input(subgraph, main_view::InDebugMode, visibility_debug_mode::normal_map)
                    .assert_value();
                break;

            case viewport_mode::normals:
                frameGraph.set_input(subgraph, main_view::InDebugMode, visibility_debug_mode::normals).assert_value();
                break;

            case viewport_mode::tangents:
                frameGraph.set_input(subgraph, main_view::InDebugMode, visibility_debug_mode::tangents).assert_value();
                break;

            case viewport_mode::bitangents:
                frameGraph.set_input(subgraph, main_view::InDebugMode, visibility_debug_mode::bitangents)
                    .assert_value();
                break;

            case viewport_mode::uv0:
                frameGraph.set_input(subgraph, main_view::InDebugMode, visibility_debug_mode::uv0).assert_value();
                break;

            case viewport_mode::meshlet:
                frameGraph.set_input(subgraph, main_view::InDebugMode, visibility_debug_mode::meshlet).assert_value();
                break;

            case viewport_mode::metalness:
                frameGraph.set_input(subgraph, main_view::InDebugMode, visibility_debug_mode::metalness).assert_value();
                break;

            case viewport_mode::roughness:
                frameGraph.set_input(subgraph, main_view::InDebugMode, visibility_debug_mode::roughness).assert_value();
                break;

            case viewport_mode::emissive:
                frameGraph.set_input(subgraph, main_view::InDebugMode, visibility_debug_mode::emissive).assert_value();
                break;

            case viewport_mode::motion_vectors:
                break;

            case viewport_mode::raytracing_debug:
                break;

            case viewport_mode::pathtracing:
                break;

            case viewport_mode::pathtracing_indirect:
                break;

            case viewport_mode::gi_surfels:
                break;

            case viewport_mode::gi_surfels_lighting:
                break;

            case viewport_mode::gi_surfels_lit:
                break;

            case viewport_mode::gi_surfels_raycount:
                break;

            case viewport_mode::gi_surfels_inconsistency:
                break;

            case viewport_mode::gi_surfels_tile_coverage:
                break;

            default:
                unreachable();
                break;
            }
        }
    }

    string_view get_viewport_mode_graph_output(viewport_mode mode)
    {
        switch (mode)
        {
        case viewport_mode::lit:
            return main_view::OutLitImage;

        case viewport_mode::albedo:
            return main_view::OutDebugImage;

        case viewport_mode::normal_map:
            return main_view::OutDebugImage;

        case viewport_mode::normals:
            return main_view::OutDebugImage;

        case viewport_mode::tangents:
            return main_view::OutDebugImage;

        case viewport_mode::bitangents:
            return main_view::OutDebugImage;

        case viewport_mode::uv0:
            return main_view::OutDebugImage;

        case viewport_mode::meshlet:
            return main_view::OutDebugImage;

        case viewport_mode::metalness:
            return main_view::OutDebugImage;

        case viewport_mode::roughness:
            return main_view::OutDebugImage;

        case viewport_mode::emissive:
            return main_view::OutDebugImage;

        case viewport_mode::motion_vectors:
            return main_view::OutMotionVectors;

        case viewport_mode::raytracing_debug:
            return main_view::OutRTDebugImage;

        case viewport_mode::pathtracing:
            return main_view::OutPathTracingImage;

        case viewport_mode::pathtracing_indirect:
            return main_view::OutPathTracingIndirectImage;

        case viewport_mode::gi_surfels:
            return main_view::OutGISurfelsImage;

        case viewport_mode::gi_surfels_lighting:
            return main_view::OutGiSurfelsLightingImage;

        case viewport_mode::gi_surfels_lit:
            return main_view::OutGiSurfelsLitImage;

        case viewport_mode::gi_surfels_raycount:
            return main_view::OutGiSurfelsRayCount;

        case viewport_mode::gi_surfels_inconsistency:
            return main_view::OutGiSurfelsInconsistency;

        case viewport_mode::gi_surfels_tile_coverage:
            return main_view::OutGiSurfelsTileCoverage;

        default:
            unreachable();
        }
    }
}