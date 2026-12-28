#include <oblo/particles/particle_resources.hpp>

#include <oblo/core/filesystem/file.hpp>
#include <oblo/properties/property_value_wrapper.hpp>
#include <oblo/properties/serialization/data_document.hpp>
#include <oblo/properties/serialization/json.hpp>

namespace oblo
{
    namespace
    {
        constexpr hashed_string_view kResCapacity = "capacity"_hsv;
        constexpr hashed_string_view kResBlendMode = "blendMode"_hsv;
        constexpr hashed_string_view kResShape = "shape"_hsv;
        constexpr hashed_string_view kResAlignment = "alignment"_hsv;
        constexpr hashed_string_view kResStretchFactor = "stretchFactor"_hsv;
        constexpr hashed_string_view kResSoftFadeDistance = "softFadeDistance"_hsv;
        constexpr hashed_string_view kResInjectIntoFog = "emitLightIntoFog"_hsv;
        constexpr hashed_string_view kResTextureAsset = "textureAsset"_hsv;

        constexpr hashed_string_view kVulkanSpirv = "vulkanSpirv"_hsv;
        constexpr hashed_string_view kSpawn = "spawn"_hsv;
        constexpr hashed_string_view kUpdate = "update"_hsv;
        constexpr hashed_string_view kRenderVert = "renderVert"_hsv;
        constexpr hashed_string_view kRenderFrag = "renderFrag"_hsv;
    }

    expected<> save(const compiled_particle_system& system, cstring_view destination)
    {
        data_document doc;
        doc.init();

        const u32 root = doc.get_root();
        doc.child_value(root, kResCapacity, property_value_wrapper{system.desc.capacity});
        doc.child_value(root, kResBlendMode, property_value_wrapper{u32(system.desc.blendMode)});
        doc.child_value(root, kResShape, property_value_wrapper{u32(system.desc.shape)});
        doc.child_value(root, kResAlignment, property_value_wrapper{u32(system.desc.alignment)});
        doc.child_value(root, kResStretchFactor, property_value_wrapper{system.desc.stretchFactor});
        doc.child_value(root, kResSoftFadeDistance, property_value_wrapper{system.desc.softFadeDistance});
        doc.child_value(root, kResInjectIntoFog, property_value_wrapper{system.desc.emitLightIntoFog});
        doc.child_value(root, kResTextureAsset, property_value_wrapper{system.desc.textureAsset});

        const u32 spv = doc.child_object(root, kVulkanSpirv);
        doc.child_value(spv, kSpawn, property_value_wrapper{system.vulkanSpirv.spawn.id});
        doc.child_value(spv, kUpdate, property_value_wrapper{system.vulkanSpirv.update.id});
        doc.child_value(spv, kRenderVert, property_value_wrapper{system.vulkanSpirv.renderVert.id});
        doc.child_value(spv, kRenderFrag, property_value_wrapper{system.vulkanSpirv.renderFrag.id});

        return json::write(doc, destination);
    }

    expected<> load(compiled_particle_system& system, cstring_view source)
    {
        data_document doc;
        doc.init();

        if (const auto res = json::read(doc, source); !res)
        {
            return res.error();
        }

        const u32 root = doc.get_root();

        if (const u32 n = doc.find_child(root, kResCapacity); n != data_node::Invalid)
        {
            system.desc.capacity = doc.read_u32(n).value_or(system.desc.capacity);
        }

        if (const u32 n = doc.find_child(root, kResBlendMode); n != data_node::Invalid)
        {
            system.desc.blendMode = static_cast<particle_blend_mode>(doc.read_u32(n).value_or(0u));
        }

        if (const u32 n = doc.find_child(root, kResShape); n != data_node::Invalid)
        {
            system.desc.shape = static_cast<particle_shape>(doc.read_u32(n).value_or(0u));
        }

        if (const u32 n = doc.find_child(root, kResAlignment); n != data_node::Invalid)
        {
            system.desc.alignment = static_cast<particle_alignment>(doc.read_u32(n).value_or(0u));
        }

        if (const u32 n = doc.find_child(root, kResStretchFactor); n != data_node::Invalid)
        {
            system.desc.stretchFactor = doc.read_f32(n).value_or(system.desc.stretchFactor);
        }

        if (const u32 n = doc.find_child(root, kResSoftFadeDistance); n != data_node::Invalid)
        {
            system.desc.softFadeDistance = doc.read_f32(n).value_or(system.desc.softFadeDistance);
        }

        if (const u32 n = doc.find_child(root, kResInjectIntoFog); n != data_node::Invalid)
        {
            system.desc.emitLightIntoFog = doc.read_bool(n).value_or(system.desc.emitLightIntoFog);
        }

        if (const u32 n = doc.find_child(root, kResTextureAsset); n != data_node::Invalid)
        {
            system.desc.textureAsset = doc.read_uuid(n).value_or(uuid{});
        }

        if (const u32 spv = doc.find_child(root, kVulkanSpirv); spv != data_node::Invalid)
        {
            if (const u32 n = doc.find_child(spv, kSpawn); n != data_node::Invalid)
            {
                system.vulkanSpirv.spawn.id = doc.read_uuid(n).value_or(uuid{});
            }

            if (const u32 n = doc.find_child(spv, kUpdate); n != data_node::Invalid)
            {
                system.vulkanSpirv.update.id = doc.read_uuid(n).value_or(uuid{});
            }

            if (const u32 n = doc.find_child(spv, kRenderVert); n != data_node::Invalid)
            {
                system.vulkanSpirv.renderVert.id = doc.read_uuid(n).value_or(uuid{});
            }

            if (const u32 n = doc.find_child(spv, kRenderFrag); n != data_node::Invalid)
            {
                system.vulkanSpirv.renderFrag.id = doc.read_uuid(n).value_or(uuid{});
            }
        }

        return no_error;
    }

    expected<> load(compiled_shader_blob& blob, cstring_view source)
    {
        blob.data.clear();

        if (!filesystem::load_binary_file_into_memory(blob.data, source))
        {
            return "Failed to load compiled shader blob"_err;
        }

        return no_error;
    }
}
