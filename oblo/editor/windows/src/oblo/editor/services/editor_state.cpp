#include <oblo/editor/services/editor_state.hpp>

#include <oblo/core/filesystem/filesystem.hpp>
#include <oblo/core/formatters/uuid_formatter.hpp>
#include <oblo/core/span.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/properties/property_value_wrapper.hpp>
#include <oblo/properties/serialization/data_document.hpp>
#include <oblo/properties/serialization/json.hpp>

#include <charconv>

namespace oblo::editor
{
    namespace
    {
        bool parse_u32(string_view s, u32& outValue)
        {
            const char* const begin = s.data();
            const char* const end = s.data() + s.size();
            const auto [ptr, ec] = std::from_chars(begin, end, outValue);
            return ec == std::errc{} && ptr == end;
        }

        bool read_vec3(const data_document& doc, u32 node, vec3& out)
        {
            if (node == data_node::Invalid || !doc.is_array(node) || doc.children_count(node) != 3)
            {
                return false;
            }

            f32 values[3]{};
            u32 index = 0;

            for (const u32 child : doc.children(node))
            {
                const auto v = doc.read_f32(child);
                if (!v)
                {
                    return false;
                }

                values[index++] = *v;
            }

            out = {values[0], values[1], values[2]};
            return true;
        }

        bool read_quaternion(const data_document& doc, u32 node, quaternion& out)
        {
            if (node == data_node::Invalid || !doc.is_array(node) || doc.children_count(node) != 4)
            {
                return false;
            }

            f32 values[4]{};
            u32 index = 0;

            for (const u32 child : doc.children(node))
            {
                const auto v = doc.read_f32(child);
                if (!v)
                {
                    return false;
                }

                values[index++] = *v;
            }

            out = {values[0], values[1], values[2], values[3]};
            return true;
        }

        void write_f32_array(data_document& doc, u32 parent, hashed_string_view key, span<const f32> values)
        {
            const u32 count = values.size32();
            const u32 arr = doc.child_array(parent, key, count);
            const auto range = doc.children(arr);
            auto it = range.begin();

            for (u32 i = 0; i < count; ++i, ++it)
            {
                const u32 elem = *it;
                doc.make_value(elem, property_value_wrapper{values[i]});
            }
        }
    }

    expected<> editor_state::load(cstring_view filePath)
    {
        m_lastScene = {};
        m_viewportCounts.clear();
        m_scenes.clear();

        if (!filesystem::exists(filePath).value_or(false))
        {
            return no_error;
        }

        data_document doc;

        if (!json::read(doc, filePath))
        {
            return "Failed to read editor state file"_err;
        }

        const u32 root = doc.get_root();
        if (root == data_node::Invalid || !doc.is_object(root))
        {
            return "Invalid editor state format"_err;
        }

        if (const u32 lastSceneNode = doc.find_child(root, "lastScene"_hsv); lastSceneNode != data_node::Invalid)
        {
            if (const auto lastSceneStr = doc.read_string(lastSceneNode))
            {
                uuid parsed{};
                if (parsed.parse_from(lastSceneStr->str()))
                {
                    m_lastScene = parsed;
                }
            }
        }

        const u32 countsNode = doc.find_child(root, "viewportCounts"_hsv);
        if (countsNode != data_node::Invalid && doc.is_object(countsNode))
        {
            for (const u32 countNode : doc.children(countsNode))
            {
                if (const auto countVal = doc.read_u32(countNode))
                {
                    m_viewportCounts[string{doc.get_node_name(countNode)}] = *countVal;
                }
            }
        }

        const u32 scenesNode = doc.find_child(root, "scenes"_hsv);
        if (scenesNode != data_node::Invalid && doc.is_object(scenesNode))
        {
            for (const u32 sceneNode : doc.children(scenesNode))
            {
                if (!doc.is_object(sceneNode))
                {
                    continue;
                }

                uuid sceneId{};
                if (!sceneId.parse_from(doc.get_node_name(sceneNode)))
                {
                    continue;
                }

                const u32 viewportsNode = doc.find_child(sceneNode, "viewports"_hsv);
                if (viewportsNode == data_node::Invalid || !doc.is_object(viewportsNode))
                {
                    continue;
                }

                auto& state = m_scenes[sceneId];

                for (const u32 vpNode : doc.children(viewportsNode))
                {
                    if (!doc.is_object(vpNode))
                    {
                        continue;
                    }

                    u32 slot{};
                    if (!parse_u32(doc.get_node_name(vpNode), slot))
                    {
                        continue;
                    }

                    viewport_camera_state cam{};
                    const bool hasPos = read_vec3(doc, doc.find_child(vpNode, "position"_hsv), cam.position);
                    const bool hasRot =
                        read_quaternion(doc, doc.find_child(vpNode, "orientation"_hsv), cam.orientation);

                    if (hasPos && hasRot)
                    {
                        state.viewports[slot] = cam;
                    }
                }
            }
        }

        return no_error;
    }

    expected<> editor_state::save(cstring_view filePath) const
    {
        data_document doc;
        doc.init();

        const u32 root = doc.get_root();

        if (!m_lastScene.is_nil())
        {
            doc.child_value(root, "lastScene"_hsv, property_value_wrapper{m_lastScene});
        }

        if (!m_viewportCounts.empty())
        {
            const u32 countsNode = doc.child_object(root, "viewportCounts"_hsv);
            for (const auto& [editorKey, count] : m_viewportCounts)
            {
                if (count > 0)
                {
                    doc.child_value(countsNode, hashed_string_view{editorKey}, property_value_wrapper{count});
                }
            }
        }

        const u32 scenesNode = doc.child_object(root, "scenes"_hsv);

        string_builder buffer;

        for (const auto& [sceneId, state] : m_scenes)
        {
            if (state.viewports.empty())
            {
                continue;
            }

            buffer.clear().format("{}", sceneId);
            const u32 sceneNode = doc.child_object(scenesNode, buffer.as<hashed_string_view>());
            const u32 viewportsNode = doc.child_object(sceneNode, "viewports"_hsv);

            for (const auto& [slot, cam] : state.viewports)
            {
                buffer.clear().format("{}", slot);
                const u32 vpNode = doc.child_object(viewportsNode, buffer.as<hashed_string_view>());

                const f32 pos[3] = {cam.position.x, cam.position.y, cam.position.z};
                const f32 rot[4] = {cam.orientation.x, cam.orientation.y, cam.orientation.z, cam.orientation.w};

                write_f32_array(doc, vpNode, "position"_hsv, pos);
                write_f32_array(doc, vpNode, "orientation"_hsv, rot);
            }
        }

        string_builder parentDir;
        filesystem::parent_path(filePath, parentDir);

        if (!parentDir.empty())
        {
            if (const auto res = filesystem::create_directories(parentDir.view()); !res)
            {
                return "Failed to create editor state directory"_err;
            }
        }

        return json::write(doc, filePath);
    }

    uuid editor_state::get_last_scene() const
    {
        return m_lastScene;
    }

    void editor_state::set_last_scene(const uuid& sceneId)
    {
        m_lastScene = sceneId;
    }

    bool editor_state::try_get_viewport_camera(const uuid& sceneId, u32 slot, viewport_camera_state& outState) const
    {
        const auto sceneIt = m_scenes.find(sceneId);
        if (sceneIt == m_scenes.end())
        {
            return false;
        }

        const auto vpIt = sceneIt->second.viewports.find(slot);
        if (vpIt == sceneIt->second.viewports.end())
        {
            return false;
        }

        outState = vpIt->second;
        return true;
    }

    void editor_state::set_viewport_camera(const uuid& sceneId, u32 slot, const viewport_camera_state& state)
    {
        if (sceneId.is_nil())
        {
            return;
        }

        m_scenes[sceneId].viewports[slot] = state;
    }

    u32 editor_state::get_viewport_count(string_view editorKey) const
    {
        const auto it = m_viewportCounts.find(string{editorKey});
        if (it == m_viewportCounts.end())
        {
            return 0;
        }

        return it->second;
    }

    void editor_state::set_viewport_count(string_view editorKey, u32 count)
    {
        if (editorKey.empty())
        {
            return;
        }

        m_viewportCounts[string{editorKey}] = count;
    }
}
