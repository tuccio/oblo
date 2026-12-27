#pragma once

#include <oblo/core/uuid.hpp>
#include <oblo/ecs/forward.hpp>
#include <oblo/editor/services/editor_world.hpp>
#include <oblo/editor/services/scene_undo.hpp>
#include <oblo/editor/services/selected_entities.hpp>
#include <oblo/editor/services/undo_stack.hpp>
#include <oblo/editor/services/update_dispatcher.hpp>
#include <oblo/editor/window_handle.hpp>
#include <oblo/input/input_queue.hpp>
#include <oblo/runtime/runtime.hpp>
#include <oblo/scene/resources/entity_hierarchy.hpp>

namespace oblo
{
    class asset_registry;
    class data_document;
    class property_registry;
    class resource_registry;
}

namespace oblo::editor
{
    class editor_state;
    class input_capture;
    class window_manager;
    struct window_update_context;

    class scene_editing_window final
    {
    public:
        enum class editor_mode : u8;

    public:
        ~scene_editing_window();

        bool init(const window_update_context& ctx);
        bool update(const window_update_context& ctx);
        void on_close();

        expected<> load_scene(asset_registry& assetRegistry, const uuid& assetId);
        expected<> save_scene(asset_registry& assetRegistry) const;

    private:
        void start_simulation();
        void stop_simulation();

        /// @brief Wipes the current scene, copying the source hierarchy into it.
        /// @remarks When the simulation is active, the simulation world will be wiped, leaving the original scene
        /// untouched.
        expected<> copy_current_from(const entity_hierarchy& source, editor_mode newMode);

        /// @brief Copies the current editor scene into the destination.
        /// @remarks When the simulation is active, this method will still copy the original scene, as it appeared
        /// before simulation started.
        expected<> copy_scene_to(entity_hierarchy& destination) const;

        static expected<> copy_to(const ecs::entity_registry& source, entity_hierarchy& destination);

    private:
        runtime m_scene;
        entity_hierarchy m_sceneBackup;
        editor_world m_editorWorld;
        undo_stack m_undoStack;
        scene_undo_context m_sceneUndoContext;

        const property_registry* m_propertyRegistry{};
        const resource_registry* m_resourceRegistry{};
        const input_queue* m_editorInputQueue{};
        input_capture* m_inputCapture{};
        input_queue m_runtimeInputQueue;
        update_subscriptions* m_updateSubscriptions{};
        editor_state* m_editorState{};
        window_manager* m_windowManager{};
        window_handle m_windowHandle{};

        time m_lastFrameTime{};
        h32<update_subscriber> m_subscription{};
        editor_mode m_editorMode{};
        uuid m_assetId{};
    };
}