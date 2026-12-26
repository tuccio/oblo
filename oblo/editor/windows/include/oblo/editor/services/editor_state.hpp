#pragma once

#include <oblo/core/expected.hpp>
#include <oblo/core/string/cstring_view.hpp>
#include <oblo/core/string/string.hpp>
#include <oblo/core/string/string_view.hpp>
#include <oblo/core/unordered_map.hpp>
#include <oblo/core/uuid.hpp>
#include <oblo/math/quaternion.hpp>
#include <oblo/math/vec3.hpp>

namespace oblo::editor
{
    namespace editor_options
    {
        inline constexpr uuid ReopenLastScene{"7e4c1a8b-2d3f-4b91-a6e5-1c8d9f0a2b3c"_uuid};
    }

    struct viewport_camera_state
    {
        vec3 position{};
        quaternion orientation{quaternion::identity()};
    };

    class editor_state
    {
    public:
        expected<> load(cstring_view filePath);
        expected<> save(cstring_view filePath) const;

        uuid get_last_scene() const;
        void set_last_scene(const uuid& sceneId);

        bool try_get_viewport_camera(const uuid& sceneId, u32 slot, viewport_camera_state& outState) const;
        void set_viewport_camera(const uuid& sceneId, u32 slot, const viewport_camera_state& state);

        u32 get_viewport_count(string_view editorKey) const;
        void set_viewport_count(string_view editorKey, u32 count);

    private:
        struct scene_state
        {
            unordered_map<u32, viewport_camera_state> viewports;
        };

    private:
        uuid m_lastScene{};
        unordered_map<string, u32> m_viewportCounts;
        unordered_map<uuid, scene_state> m_scenes;
    };
}
