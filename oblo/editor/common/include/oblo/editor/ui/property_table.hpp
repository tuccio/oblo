#pragma once

#include <oblo/core/string/string_view.hpp>
#include <oblo/core/types.hpp>
#include <oblo/ui/ui.hpp>

namespace oblo
{
    namespace ui
    {
        class context;
    }

    struct mat4;
    struct quaternion;
    struct vec2;
    struct vec3;
    struct vec3u;
    struct vec4;
    struct uuid;

    struct degrees_tag;
    struct radians_tag;

    template <typename Tag>
    struct angle;

    using degrees = angle<degrees_tag>;
    using radians = angle<radians_tag>;

    struct type_id;

    namespace reflection
    {
        class reflection_registry;
    }
}

namespace oblo::editor
{
    class artifact_picker;

    namespace property_table
    {
        using id_t = i32;

        void set_ui_context(ui::context* ctx);
        ui::context* get_ui_context();

        [[nodiscard]] bool begin();
        [[nodiscard]] bool begin(const vec2& size, f32 rowHeight);
        [[nodiscard]] bool begin_with_action_column();
        void end();

        bool add_action_button(id_t id, string_view icon, bool enabled);

        void add_empty(string_view name);

        bool add(id_t id, string_view name, bool& v);
        bool add(id_t id, string_view name, i32& v);
        bool add(id_t id, string_view name, i64& v);
        bool add(id_t id, string_view name, u32& v);
        bool add(id_t id, string_view name, u64& v);
        bool add(id_t id, string_view name, f32& v);

        bool add(id_t id, string_view name, vec2& v);
        bool add(id_t id, string_view name, vec3& v);
        bool add(id_t id, string_view name, vec3u& v);
        bool add(id_t id, string_view name, vec4& v);

        bool add(id_t id, string_view name, mat4& v);

        bool add(id_t id, string_view name, quaternion& v);

        bool add(id_t id, string_view name, degrees& v);
        bool add(id_t id, string_view name, radians& v);

        bool add_color(id_t id, string_view name, vec3& v);

        bool add(id_t id, string_view name, uuid& anyUuid);

        bool add(id_t id, string_view name, uuid& artifactId, artifact_picker& picker, const uuid& typeUuid);

        bool add_human_readable_bytes(id_t id, string_view name, usize bytes);

        bool add_enum(id_t id,
            string_view name,
            void* v,
            const type_id& typeId,
            const reflection::reflection_registry& reflection);

        ui::text_input_result add_input_text(id_t id, string_view name, char* buffer, u32& length, u32 capacity);
    };
}