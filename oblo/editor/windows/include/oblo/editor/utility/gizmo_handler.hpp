#pragma once

#include <oblo/core/span.hpp>
#include <oblo/core/unique_ptr.hpp>
#include <oblo/ecs/handles.hpp>
#include <oblo/math/quaternion.hpp>
#include <oblo/math/vec2.hpp>
#include <oblo/math/vec3.hpp>

namespace oblo
{
    namespace ui
    {
        class context;
    }

    class resource_registry;
    struct viewport_component;
}

namespace oblo::ecs
{
    class entity_registry;
}

namespace oblo::editor
{
    class gizmo_handler
    {
    public:
        enum class operation : u8
        {
            translation,
            rotation,
            scale
        };

        struct transform_commit
        {
            ecs::entity entity{};
            bool isJoint{};
            u32 jointIndex{};
            vec3 beforePosition{};
            quaternion beforeRotation{quaternion::identity()};
            vec3 beforeScale{vec3::splat(1.f)};
            vec3 afterPosition{};
            quaternion afterRotation{quaternion::identity()};
            vec3 afterScale{vec3::splat(1.f)};
            operation op{};
        };

    public:
        gizmo_handler();
        gizmo_handler(const gizmo_handler&) = delete;
        gizmo_handler(gizmo_handler&&) noexcept = delete;
        ~gizmo_handler();

        gizmo_handler& operator=(const gizmo_handler&) = delete;
        gizmo_handler& operator=(gizmo_handler&&) noexcept = delete;

        void init();
        void set_id(u32 id);
        void set_ui_context(ui::context* ctx);

        operation get_operation() const;
        void set_operation(operation op);

        bool handle(const resource_registry& resources,
            ecs::entity_registry& reg,
            span<const ecs::entity> entities,
            vec2 origin,
            vec2 size,
            ecs::entity cameraEntity,
            viewport_component* viewport,
            transform_commit* outCommit = nullptr);

    private:
        struct impl;
        unique_ptr<impl> m_impl;
    };
}
