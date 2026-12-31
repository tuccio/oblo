#pragma once

#include <oblo/core/dynamic_array.hpp>
#include <oblo/core/string/cstring_view.hpp>
#include <oblo/core/string/hashed_string_view.hpp>
#include <oblo/core/uuid.hpp>
#include <oblo/ecs/forward.hpp>
#include <oblo/editor/data/time_stats.hpp>
#include <oblo/editor/utility/gizmo_handler.hpp>
#include <oblo/graphics/services/scene_renderer.hpp>
#include <oblo/input/utility/fps_camera_controller.hpp>
#include <oblo/math/vec3.hpp>
#include <oblo/renderer/graph/forward.hpp>

namespace oblo
{
    class input_queue;
    class resource_registry;
    struct uuid;
}

namespace oblo::editor
{
    class editor_state;
    class editor_world;
    class incremental_id_pool;
    class selected_entities;
    struct window_update_context;

    class viewport final
    {
    public:
        ~viewport();

        bool init(const window_update_context& ctx);
        bool update(const window_update_context& ctx);

        vec3 get_spawn_location() const;

        void frame_selection();

    private:
        void attach_to_world();
        void detach_from_world();

        void on_close();

        void spawn_artifact(const window_update_context& ctx, uuid id);

    private:
        const resource_registry* m_resources{};
        editor_state* m_editorState{};
        editor_world* m_editorWorld{};
        ecs::entity_registry* m_entities{};
        scene_renderer* m_sceneRenderer{};
        selected_entities* m_selection{};
        incremental_id_pool* m_idPool{};
        const input_queue* m_inputQueue{};
        ecs::entity m_entity{};
        h32<frame_graph_subgraph> m_viewGraph{};
        fps_camera_controller m_cameraController;
        u32 m_viewportId{};
        u32 m_viewportSlot{};
        bool m_hasViewportSlot{};
        uuid m_loadedSceneId{};
        gizmo_handler m_gizmoHandler{};
        dynamic_array<hashed_string_view> m_viewportModes;
        frame_graph* m_frameGraph{};
        f32 m_fpsAccumTime{};
        u32 m_fpsAccumFrames{};
        f32 m_smoothedFps{};
        f32 m_smoothedFrameMs{};
        bool m_showFps{true};
        bool m_needsAutoFrame{false};
    };
}