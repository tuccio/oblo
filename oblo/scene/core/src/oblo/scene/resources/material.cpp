#include <oblo/scene/resources/material.hpp>

#include <oblo/core/overload.hpp>
#include <oblo/core/uuid.hpp>
#include <oblo/log/log.hpp>
#include <oblo/math/vec2.hpp>
#include <oblo/math/vec3.hpp>
#include <oblo/math/vec4.hpp>
#include <oblo/core/struct_apply.hpp>
#include <oblo/properties/property_kind.hpp>
#include <oblo/properties/property_registry.hpp>
#include <oblo/properties/serialization/data_document.hpp>
#include <oblo/properties/serialization/json.hpp>
#include <oblo/properties/serialization/visit.hpp>
#include <oblo/resource/resource_ref.hpp>
#include <oblo/scene/resources/pbr_properties.hpp>

namespace oblo
{
    void material::set_property(
        hashed_string_view name, material_property_type type, const material_data_storage& value)
    {
        const auto mapIt = m_map.find(name);

        if (mapIt == m_map.end())
        {
            const auto [it, ok] = m_map.emplace(name.as<string>(), m_properties.size());
            m_properties.emplace_back(hashed_string_view{it->first}, type, value);
            return;
        }

        auto& p = m_properties[mapIt->second];
        p.type = type;
        p.storage = value;
    }

    const material_property* material::get_property(const hashed_string_view name) const
    {
        const auto it = m_map.find(name);

        if (it == m_map.end())
        {
            return nullptr;
        }

        return &m_properties[it->second];
    }

    span<const material_property> material::get_properties() const
    {
        return m_properties;
    }

    expected<> material::save(cstring_view destination) const
    {
        data_document doc;

        doc.init();

        const u32 root = doc.get_root();

        const u32 properties = doc.child_object(root, "properties"_hsv);

        for (const auto& property : m_properties)
        {
            const auto propertyNode = doc.child_object(properties, property.name);

            doc.child_value(propertyNode, "type", property_kind::u8, as_bytes(span{&property.type, 1}));

            constexpr hashed_string_view valueLabel{"value"};

            switch (property.type)
            {
            case material_property_type::f32:
                doc.child_value(propertyNode, valueLabel, property_kind::f32, span{property.storage.buffer});
                break;

            case material_property_type::vec2: {
                auto* const v = reinterpret_cast<const float*>(property.storage.buffer);

                const auto valueNode = doc.child_object(propertyNode, valueLabel);

                doc.child_value(valueNode, "x", property_kind::f32, as_bytes(span{v + 0, 1}));
                doc.child_value(valueNode, "y", property_kind::f32, as_bytes(span{v + 1, 1}));
            }
            break;

            case material_property_type::linear_color_rgb_f32:
                [[fallthrough]];
            case material_property_type::vec3: {
                auto* const v = reinterpret_cast<const float*>(property.storage.buffer);

                const auto valueNode = doc.child_object(propertyNode, valueLabel);

                doc.child_value(valueNode, "x", property_kind::f32, as_bytes(span{v + 0, 1}));
                doc.child_value(valueNode, "y", property_kind::f32, as_bytes(span{v + 1, 1}));
                doc.child_value(valueNode, "z", property_kind::f32, as_bytes(span{v + 2, 1}));
            }
            break;

            case material_property_type::vec4: {
                auto* const v = reinterpret_cast<const float*>(property.storage.buffer);

                const auto valueNode = doc.child_object(propertyNode, valueLabel);

                doc.child_value(valueNode, "x", property_kind::f32, as_bytes(span{v + 0, 1}));
                doc.child_value(valueNode, "y", property_kind::f32, as_bytes(span{v + 1, 1}));
                doc.child_value(valueNode, "z", property_kind::f32, as_bytes(span{v + 2, 1}));
                doc.child_value(valueNode, "w", property_kind::f32, as_bytes(span{v + 3, 1}));
            }
            break;

            case material_property_type::texture:
                doc.child_value(propertyNode, valueLabel, property_kind::uuid, span{property.storage.buffer});
                break;
            }
        }

        return json::write(doc, destination);
    }

    namespace
    {
        bool find_pbr_property_type(hashed_string_view name, material_property_type& outType)
        {
            bool found = false;
            pbr::properties pbr;
            struct_apply(
                [&](auto&&... descs)
                {
                    auto check = [&](const material_property_descriptor& desc)
                    {
                        if (!found && desc.name == name)
                        {
                            outType = desc.type;
                            found = true;
                        }
                    };
                    (check(descs), ...);
                },
                pbr);
            return found;
        }

        bool read_f32_flexible(const data_document& doc, u32 node, f32& outVal)
        {
            if (const auto f = doc.read_f32(node))
            {
                outVal = *f;
                return true;
            }
            if (const auto d = doc.read_f64(node))
            {
                outVal = f32(*d);
                return true;
            }
            if (const auto u = doc.read_u32(node))
            {
                outVal = f32(*u);
                return true;
            }
            if (const auto u = doc.read_u64(node))
            {
                outVal = f32(*u);
                return true;
            }
            return false;
        }

        bool read_vec_flexible(const data_document& doc, u32 valueNode, span<f32> outComps)
        {
            if (doc.is_array(valueNode))
            {
                if (doc.children_count(valueNode) != outComps.size())
                {
                    return false;
                }
                usize i = 0;
                for (const u32 c : doc.children(valueNode))
                {
                    if (!read_f32_flexible(doc, c, outComps[i++]))
                    {
                        return false;
                    }
                }
                return true;
            }

            if (doc.is_object(valueNode))
            {
                constexpr hashed_string_view names[] = {"x"_hsv, "y"_hsv, "z"_hsv, "w"_hsv};
                for (usize i = 0; i < outComps.size(); ++i)
                {
                    const u32 c = doc.find_child(valueNode, names[i]);
                    if (c == data_node::Invalid || !read_f32_flexible(doc, c, outComps[i]))
                    {
                        return false;
                    }
                }
                return true;
            }

            return false;
        }

        void apply_material_value(
            material& mat, hashed_string_view key, material_property_type propType, const data_document& doc, u32 valueIndex)
        {
            switch (propType)
            {
            case material_property_type::f32: {
                f32 v{};
                if (!read_f32_flexible(doc, valueIndex, v))
                {
                    log::warn("Skipping material property '{}': expected f32 value", key);
                    break;
                }
                mat.set_property(key, v);
                break;
            }

            case material_property_type::vec2: {
                f32 c[2]{};
                if (!read_vec_flexible(doc, valueIndex, c))
                {
                    log::warn("Skipping material property '{}': expected vec2 value", key);
                    break;
                }
                mat.set_property(key, vec2{c[0], c[1]});
                break;
            }

            case material_property_type::linear_color_rgb_f32:
            case material_property_type::vec3: {
                f32 c[3]{};
                if (!read_vec_flexible(doc, valueIndex, c))
                {
                    log::warn("Skipping material property '{}': expected vec3 value", key);
                    break;
                }
                const vec3 v{c[0], c[1], c[2]};
                if (propType == material_property_type::linear_color_rgb_f32)
                {
                    mat.set_property<material_type_tag::linear_color>(key, v);
                }
                else
                {
                    mat.set_property(key, v);
                }
                break;
            }

            case material_property_type::vec4: {
                f32 c[4]{};
                if (!read_vec_flexible(doc, valueIndex, c))
                {
                    log::warn("Skipping material property '{}': expected vec4 value", key);
                    break;
                }
                mat.set_property(key, vec4{c[0], c[1], c[2], c[3]});
                break;
            }

            case material_property_type::texture: {
                if (const auto u = doc.read_uuid(valueIndex))
                {
                    mat.set_property(key, resource_ref<texture>{*u});
                    break;
                }
                if (const auto s = doc.read_string(valueIndex))
                {
                    uuid parsed{};
                    if (parsed.parse_from(s->str()))
                    {
                        mat.set_property(key, resource_ref<texture>{parsed});
                        break;
                    }
                }
                log::warn("Skipping material property '{}': expected texture uuid value", key);
                break;
            }

            default:
                log::warn("Skipping material property '{}': unknown type {}", key, u32(propType));
                break;
            }
        }

        void apply_material_properties_from_doc(material& mat, const data_document& doc, u32 properties)
        {
            for (const auto index : doc.children(properties))
            {
                if (!doc.is_object(index))
                {
                    continue;
                }

                const u32 typeIndex = doc.find_child(index, "type");
                const u32 valueIndex = doc.find_child(index, "value");

                if (typeIndex == data_node::Invalid || valueIndex == data_node::Invalid)
                {
                    continue;
                }

                const auto rawType = doc.read_u32(typeIndex);

                if (!rawType)
                {
                    log::warn("Skipping material property '{}': invalid type field", doc.get_node_name(index));
                    continue;
                }

                apply_material_value(mat, doc.get_node_name(index), material_property_type(*rawType), doc, valueIndex);
            }
        }
    }

    expected<> material::load(cstring_view source)
    {
        m_map.clear();
        m_properties.clear();

        data_document doc;

        if (const auto e = json::read(doc, source); !e)
        {
            return e;
        }

        const auto root = doc.get_root();

        const u32 properties = doc.find_child(root, "properties"_hsv);

        if (!doc.is_object(properties))
        {
            return "Incorrect JSON format for material"_err;
        }

        apply_material_properties_from_doc(*this, doc, properties);
        return no_error;
    }

    expected<> material::apply_patch(const data_document& patch)
    {
        if (!patch.is_initialized() || patch.get_root() == data_node::Invalid || !patch.is_object(patch.get_root()))
        {
            return "Invalid material override patch document"_err;
        }

        const u32 properties = patch.find_child(patch.get_root(), "properties"_hsv);

        if (properties == data_node::Invalid)
        {
            return no_error;
        }

        if (!patch.is_object(properties))
        {
            return "Incorrect JSON format for material override patch"_err;
        }

        for (const u32 valueNode : patch.children(properties))
        {
            const auto key = patch.get_node_name(valueNode);

            material_property_type targetType{};
            if (const auto* existing = get_property(key))
            {
                targetType = existing->type;
            }
            else if (!find_pbr_property_type(key, targetType))
            {
                log::warn("Skipping material override for unknown property '{}'", key);
                continue;
            }

            apply_material_value(*this, key, targetType, patch, valueNode);
        }

        return no_error;
    }

    expected<> material::save_patch(data_document& outPatch, span<const hashed_string_view> keys) const
    {
        if (!outPatch.is_initialized())
        {
            outPatch.init();
        }

        const u32 root = outPatch.get_root();
        const u32 propsNode = outPatch.child_object(root, "properties"_hsv);

        for (const auto& key : keys)
        {
            const auto* property = get_property(key);
            if (!property)
            {
                continue;
            }

            switch (property->type)
            {
            case material_property_type::f32:
                outPatch.child_value(propsNode, property->name, property_kind::f32, span{property->storage.buffer});
                break;

            case material_property_type::vec2: {
                const auto* v = reinterpret_cast<const float*>(property->storage.buffer);
                const u32 arr = outPatch.child_array(propsNode, property->name);
                outPatch.make_value(outPatch.array_push_back(arr), property_kind::f32, as_bytes(span{v + 0, 1}));
                outPatch.make_value(outPatch.array_push_back(arr), property_kind::f32, as_bytes(span{v + 1, 1}));
                break;
            }

            case material_property_type::linear_color_rgb_f32:
            case material_property_type::vec3: {
                const auto* v = reinterpret_cast<const float*>(property->storage.buffer);
                const u32 arr = outPatch.child_array(propsNode, property->name);
                outPatch.make_value(outPatch.array_push_back(arr), property_kind::f32, as_bytes(span{v + 0, 1}));
                outPatch.make_value(outPatch.array_push_back(arr), property_kind::f32, as_bytes(span{v + 1, 1}));
                outPatch.make_value(outPatch.array_push_back(arr), property_kind::f32, as_bytes(span{v + 2, 1}));
                break;
            }

            case material_property_type::vec4: {
                const auto* v = reinterpret_cast<const float*>(property->storage.buffer);
                const u32 arr = outPatch.child_array(propsNode, property->name);
                outPatch.make_value(outPatch.array_push_back(arr), property_kind::f32, as_bytes(span{v + 0, 1}));
                outPatch.make_value(outPatch.array_push_back(arr), property_kind::f32, as_bytes(span{v + 1, 1}));
                outPatch.make_value(outPatch.array_push_back(arr), property_kind::f32, as_bytes(span{v + 2, 1}));
                outPatch.make_value(outPatch.array_push_back(arr), property_kind::f32, as_bytes(span{v + 3, 1}));
                break;
            }

            case material_property_type::texture:
                outPatch.child_value(propsNode, property->name, property_kind::uuid, span{property->storage.buffer});
                break;
            }
        }

        return no_error;
    }

    type_id material_property::get_property_type_id() const
    {
        switch (type)
        {
        case material_property_type::f32:
            return get_type_id<f32>();

        case material_property_type::vec2:
            return get_type_id<vec2>();

        case material_property_type::vec3:
            return get_type_id<vec3>();

        case material_property_type::vec4:
            return get_type_id<vec4>();

        case material_property_type::linear_color_rgb_f32:
            return get_type_id<vec3>();

        case material_property_type::texture:
            return get_type_id<resource_ref<texture>>();

        default:
            unreachable();
        }
    }

    template <>
    OBLO_SCENE_API material_property_type get_material_property_type<f32, material_type_tag::none>()
    {
        return material_property_type::f32;
    }

    template <>
    OBLO_SCENE_API material_property_type get_material_property_type<vec2, material_type_tag::none>()
    {
        return material_property_type::vec2;
    }

    template <>
    OBLO_SCENE_API material_property_type get_material_property_type<vec3, material_type_tag::none>()
    {
        return material_property_type::vec3;
    }

    template <>
    OBLO_SCENE_API material_property_type get_material_property_type<vec3, material_type_tag::linear_color>()
    {
        return material_property_type::linear_color_rgb_f32;
    }

    template <>
    OBLO_SCENE_API material_property_type get_material_property_type<vec4, material_type_tag::none>()
    {
        return material_property_type::vec4;
    }

    template <>
    OBLO_SCENE_API material_property_type get_material_property_type<resource_ref<texture>, material_type_tag::none>()
    {
        return material_property_type::texture;
    }
}