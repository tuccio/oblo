#include <oblo/particles/particle_asset.hpp>

#include <oblo/properties/property_value_wrapper.hpp>
#include <oblo/properties/serialization/data_document.hpp>
#include <oblo/properties/serialization/json.hpp>

namespace oblo
{
    namespace
    {
        constexpr hashed_string_view kDesc = "desc"_hsv;
        constexpr hashed_string_view kGraph = "graph"_hsv;

        constexpr hashed_string_view kCapacity = "capacity"_hsv;
        constexpr hashed_string_view kBlendMode = "blendMode"_hsv;
        constexpr hashed_string_view kShape = "shape"_hsv;
        constexpr hashed_string_view kAlignment = "alignment"_hsv;
        constexpr hashed_string_view kStretchFactor = "stretchFactor"_hsv;
        constexpr hashed_string_view kSoftFadeDistance = "softFadeDistance"_hsv;
        constexpr hashed_string_view kInjectIntoFog = "emitLightIntoFog"_hsv;
        constexpr hashed_string_view kTextureAsset = "textureAsset"_hsv;
    }

    expected<> save(const particle_graph& asset, cstring_view destination)
    {
        data_document doc;
        doc.init();

        const u32 root = doc.get_root();
        const u32 descNode = doc.child_object(root, kDesc);
        doc.child_value(descNode, kCapacity, property_value_wrapper{asset.desc.capacity});
        doc.child_value(descNode, kBlendMode, property_value_wrapper{u32(asset.desc.blendMode)});
        doc.child_value(descNode, kShape, property_value_wrapper{u32(asset.desc.shape)});
        doc.child_value(descNode, kAlignment, property_value_wrapper{u32(asset.desc.alignment)});
        doc.child_value(descNode, kStretchFactor, property_value_wrapper{asset.desc.stretchFactor});
        doc.child_value(descNode, kSoftFadeDistance, property_value_wrapper{asset.desc.softFadeDistance});
        doc.child_value(descNode, kInjectIntoFog, property_value_wrapper{asset.desc.emitLightIntoFog});
        doc.child_value(descNode, kTextureAsset, property_value_wrapper{asset.desc.textureAsset});

        const u32 graphNode = doc.child_object(root, kGraph);

        if (const auto res = asset.graph.serialize(doc, graphNode); !res)
        {
            return res.error();
        }

        return json::write(doc, destination);
    }

    expected<> load(particle_graph& asset, const node_graph_registry& registry, cstring_view source)
    {
        data_document doc;
        doc.init();

        if (const auto res = json::read(doc, source); !res)
        {
            return res.error();
        }

        const u32 root = doc.get_root();

        if (const u32 descNode = doc.find_child(root, kDesc); descNode != data_node::Invalid)
        {
            if (const u32 n = doc.find_child(descNode, kCapacity); n != data_node::Invalid)
            {
                asset.desc.capacity = doc.read_u32(n).value_or(asset.desc.capacity);
            }

            if (const u32 n = doc.find_child(descNode, kBlendMode); n != data_node::Invalid)
            {
                asset.desc.blendMode = static_cast<particle_blend_mode>(doc.read_u32(n).value_or(0u));
            }

            if (const u32 n = doc.find_child(descNode, kShape); n != data_node::Invalid)
            {
                asset.desc.shape = static_cast<particle_shape>(doc.read_u32(n).value_or(0u));
            }

            if (const u32 n = doc.find_child(descNode, kAlignment); n != data_node::Invalid)
            {
                asset.desc.alignment = static_cast<particle_alignment>(doc.read_u32(n).value_or(0u));
            }

            if (const u32 n = doc.find_child(descNode, kStretchFactor); n != data_node::Invalid)
            {
                asset.desc.stretchFactor = doc.read_f32(n).value_or(asset.desc.stretchFactor);
            }

            if (const u32 n = doc.find_child(descNode, kSoftFadeDistance); n != data_node::Invalid)
            {
                asset.desc.softFadeDistance = doc.read_f32(n).value_or(asset.desc.softFadeDistance);
            }

            if (const u32 n = doc.find_child(descNode, kInjectIntoFog); n != data_node::Invalid)
            {
                asset.desc.emitLightIntoFog = doc.read_bool(n).value_or(asset.desc.emitLightIntoFog);
            }

            if (const u32 n = doc.find_child(descNode, kTextureAsset); n != data_node::Invalid)
            {
                asset.desc.textureAsset = doc.read_uuid(n).value_or(uuid{});
            }
        }

        asset.graph.init(registry);

        if (const u32 graphNode = doc.find_child(root, kGraph); graphNode != data_node::Invalid)
        {
            if (const auto res = asset.graph.deserialize(doc, graphNode); !res)
            {
                return res.error();
            }
        }

        return no_error;
    }
}
