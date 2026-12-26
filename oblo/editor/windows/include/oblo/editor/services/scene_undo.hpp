#pragma once

#include <oblo/core/dynamic_array.hpp>
#include <oblo/core/string/string.hpp>
#include <oblo/core/string/string_view.hpp>
#include <oblo/core/types.hpp>
#include <oblo/core/unordered_map.hpp>
#include <oblo/ecs/component_type_desc.hpp>
#include <oblo/ecs/entity_registry.hpp>
#include <oblo/ecs/handles.hpp>
#include <oblo/ecs/type_set.hpp>
#include <oblo/editor/services/undo_stack.hpp>
#include <oblo/math/mat4.hpp>
#include <oblo/math/quaternion.hpp>
#include <oblo/math/vec3.hpp>
#include <oblo/math/vec3u.hpp>
#include <oblo/properties/property_kind.hpp>
#include <oblo/properties/property_value_wrapper.hpp>

namespace oblo
{
    class property_registry;
}

namespace oblo::editor
{
    class selected_entities;

    /// @brief Tracks the live entity registry and logical-to-live entity handle remaps for scene undo commands.
    class scene_undo_context
    {
    public:
        void set_world(ecs::entity_registry* registry,
            selected_entities* selection,
            const property_registry* propertyRegistry = nullptr);
        void detach_world();

        ecs::entity_registry* get_entity_registry() const;
        selected_entities* get_selected_entities() const;
        const property_registry* get_property_registry() const;

        /// @brief Resolves a logical entity handle (from when a command was recorded) to its current live handle.
        ecs::entity resolve(ecs::entity logicalId) const;

        /// @brief Records that @p logicalId is now represented by @p liveId after recreation.
        void record_remap(ecs::entity logicalId, ecs::entity liveId);

        void clear_remaps();

    private:
        ecs::entity_registry* m_registry{};
        selected_entities* m_selection{};
        const property_registry* m_propertyRegistry{};
        unordered_map<ecs::entity, ecs::entity> m_entityRemap;
    };

    /// @brief Move-only aligned storage for a single ECS component.
    /// Uses component_type_desc::create / destroy / move / moveAssign exclusively (never assumes trivial copyability).
    class saved_component
    {
    public:
        saved_component() = default;
        saved_component(const saved_component&) = delete;
        saved_component(saved_component&& other) noexcept;
        ~saved_component();

        saved_component& operator=(const saved_component&) = delete;
        saved_component& operator=(saved_component&& other) noexcept;

        /// @brief Move-constructs the component out of @p reg into this buffer.
        bool capture_move(ecs::entity_registry& reg, ecs::entity e, ecs::component_type type);

        /// @brief Move-assigns the saved component back onto an existing component slot on @p e.
        bool restore_move_assign(ecs::entity_registry& reg, ecs::entity e) const;

        /// @brief Move-assigns the saved component into @p e and captures the previous value in @p *this.
        bool swap_with(ecs::entity_registry& reg, ecs::entity e);

        ecs::component_type get_type() const;
        bool has_value() const;

        void reset();

    private:
        void allocate(const ecs::component_type_desc& desc);

    private:
        ecs::component_type m_type{};
        ecs::component_type_desc m_desc{};
        byte* m_storage{};
        bool m_hasValue{};
    };

    /// @brief Captures and restores an entity and all its descendants with explicit parent/child hierarchy restoration
    /// and reflection-based remapping of any ecs::entity fields on restored entities.
    class saved_entity_subtree
    {
    public:
        void capture_and_destroy(scene_undo_context& ctx, ecs::entity liveRoot);
        ecs::entity restore(scene_undo_context& ctx);
        void clear();
        bool empty() const;

        ecs::entity get_root_logical_id() const;

    private:
        struct saved_entity
        {
            ecs::entity logicalId{};
            ecs::entity parentLogicalId{};
            ecs::component_and_tag_sets types{};
            dynamic_array<saved_component> components;
        };

    private:
        dynamic_array<saved_entity> m_entities;
        ecs::entity m_rootParentLogicalId{};
        usize m_rootSiblingIndex{};
    };

    // --- Concrete Scene Undo Commands ---

    class transform_command final : public undo_command
    {
    public:
        struct trs
        {
            vec3 position{};
            quaternion rotation{quaternion::identity()};
            vec3 scale{vec3::splat(1.f)};
        };

        transform_command(scene_undo_context& ctx,
            ecs::entity entity,
            const trs& before,
            const trs& after,
            bool isJoint = false,
            u32 jointIndex = 0,
            string_view description = "Transform Entity");

        void execute() override;
        void undo() override;
        void redo() override;
        string_view description() const override;

    private:
        void apply(const trs& value);

    private:
        scene_undo_context& m_ctx;
        ecs::entity m_entity{};
        trs m_before{};
        trs m_after{};
        bool m_isJoint{};
        u32 m_jointIndex{};
        string m_description;
    };

    class create_entity_command final : public undo_command
    {
    public:
        create_entity_command(scene_undo_context& ctx, ecs::entity createdEntity, string_view description = "Create Entity");

        void execute() override;
        void undo() override;
        void redo() override;
        string_view description() const override;

    private:
        scene_undo_context& m_ctx;
        ecs::entity m_logicalId{};
        saved_entity_subtree m_saved;
        string m_description;
    };

    class delete_entities_command final : public undo_command
    {
    public:
        delete_entities_command(scene_undo_context& ctx,
            span<const ecs::entity> liveEntities,
            string_view description = "Delete Entity");

        void execute() override;
        void undo() override;
        void redo() override;
        string_view description() const override;

    private:
        scene_undo_context& m_ctx;
        dynamic_array<ecs::entity> m_logicalRoots;
        dynamic_array<saved_entity_subtree> m_savedSubtrees;
        string m_description;
    };

    class rename_entity_command final : public undo_command
    {
    public:
        rename_entity_command(scene_undo_context& ctx,
            ecs::entity entity,
            string_view oldName,
            string_view newName,
            bool hadNameComponent);

        void execute() override;
        void undo() override;
        void redo() override;
        string_view description() const override;

    private:
        void apply(string_view name, bool keepComponent);

    private:
        scene_undo_context& m_ctx;
        ecs::entity m_entity{};
        string m_oldName;
        string m_newName;
        bool m_hadNameComponent{};
    };

    class reparent_entity_command final : public undo_command
    {
    public:
        reparent_entity_command(scene_undo_context& ctx,
            ecs::entity child,
            ecs::entity oldParent,
            usize oldSiblingIndex,
            ecs::entity newParent);

        void execute() override;
        void undo() override;
        void redo() override;
        string_view description() const override;

    private:
        scene_undo_context& m_ctx;
        ecs::entity m_child{};
        ecs::entity m_oldParent{};
        usize m_oldSiblingIndex{};
        ecs::entity m_newParent{};
    };

    class add_component_command final : public undo_command
    {
    public:
        add_component_command(scene_undo_context& ctx,
            ecs::entity entity,
            ecs::component_type type,
            string_view componentName);

        void execute() override;
        void undo() override;
        void redo() override;
        string_view description() const override;

    private:
        scene_undo_context& m_ctx;
        ecs::entity m_entity{};
        ecs::component_type m_type{};
        saved_component m_saved;
        string m_description;
    };

    class remove_component_command final : public undo_command
    {
    public:
        remove_component_command(scene_undo_context& ctx,
            ecs::entity entity,
            ecs::component_type type,
            string_view componentName);

        void execute() override;
        void undo() override;
        void redo() override;
        string_view description() const override;

    private:
        scene_undo_context& m_ctx;
        ecs::entity m_entity{};
        ecs::component_type m_type{};
        saved_component m_saved;
        string m_description;
    };

    class reset_component_command final : public undo_command
    {
    public:
        reset_component_command(scene_undo_context& ctx,
            ecs::entity entity,
            ecs::component_type type,
            string_view componentName);

        void execute() override;
        void undo() override;
        void redo() override;
        string_view description() const override;

    private:
        scene_undo_context& m_ctx;
        ecs::entity m_entity{};
        ecs::component_type m_type{};
        saved_component m_otherState;
        string m_description;
    };

    /// @brief Undo command for a single reflected property value inside a component (supports non-trivially-copyable
    /// strings as well as scalar/vector/quaternion/matrix/uuid/enum values via explicit typed assignment).
    class property_edit_command final : public undo_command
    {
    public:
        enum class value_kind : u8
        {
            leaf,
            string_value,
            vec3_value,
            vec3u_value,
            quaternion_value,
            mat4_value,
            raw_enum,
        };

        struct value_data
        {
            value_kind kind{value_kind::leaf};
            property_kind propKind{property_kind::enum_max};
            property_value_wrapper leaf{};
            string str{};
            vec3 v3{};
            vec3u v3u{};
            quaternion q{};
            mat4 m4{};
            u64 enumBytes{};
            u32 enumSize{};
        };

        property_edit_command(scene_undo_context& ctx,
            ecs::entity entity,
            ecs::component_type componentType,
            usize byteOffset,
            value_data before,
            value_data after,
            string_view description = "Edit Property");

        void execute() override;
        void undo() override;
        void redo() override;
        string_view description() const override;

    private:
        void apply(const value_data& data);

    private:
        scene_undo_context& m_ctx;
        ecs::entity m_entity{};
        ecs::component_type m_componentType{};
        usize m_byteOffset{};
        value_data m_before;
        value_data m_after;
        string m_description;
    };
}
