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

        constexpr hashed_string_view kVariables = "variables"_hsv;
        constexpr hashed_string_view kVarId = "id"_hsv;
        constexpr hashed_string_view kVarName = "name"_hsv;
        constexpr hashed_string_view kVarKind = "kind"_hsv;
        constexpr hashed_string_view kVarHint = "hint"_hsv;
        constexpr hashed_string_view kVarDefault = "default"_hsv;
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

        if (!system.variables.empty())
        {
            const u32 varsArr = doc.child_array(root, kVariables);
            for (const auto& var : system.variables)
            {
                const u32 varObj = doc.array_push_back(varsArr);
                doc.make_object(varObj);

                doc.child_value(varObj, kVarId, property_value_wrapper{var.id});
                doc.child_value(varObj, kVarName, property_value_wrapper{var.name.as<cstring_view>()});
                doc.child_value(varObj, kVarKind, property_value_wrapper{u32(var.kind)});
                doc.child_value(varObj, kVarHint, property_value_wrapper{u32(var.hint)});

                const u32 defArr = doc.child_array(varObj, kVarDefault, 4);
                const auto range = doc.children(defArr);
                auto it = range.begin();
                for (u32 i = 0; i < 4 && it != range.end(); ++i, ++it)
                {
                    doc.make_value(*it, property_value_wrapper{var.defaultValue.data[i]});
                }
            }
        }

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

        system.variables.clear();
        if (const u32 varsArr = doc.find_child(root, kVariables); varsArr != data_node::Invalid)
        {
            for (const u32 varObj : doc.children(varsArr))
            {
                graph_input_desc var{};

                if (const u32 n = doc.find_child(varObj, kVarId); n != data_node::Invalid)
                {
                    var.id = doc.read_uuid(n).value_or(uuid{});
                }

                if (const u32 n = doc.find_child(varObj, kVarName); n != data_node::Invalid)
                {
                    if (const auto s = doc.read_string(n))
                    {
                        var.name = string{s->str()};
                    }
                }

                if (const u32 n = doc.find_child(varObj, kVarKind); n != data_node::Invalid)
                {
                    var.kind =
                        static_cast<node_primitive_kind>(doc.read_u32(n).value_or(u32(node_primitive_kind::f32)));
                }

                if (const u32 n = doc.find_child(varObj, kVarHint); n != data_node::Invalid)
                {
                    var.hint = static_cast<graph_input_hint>(doc.read_u32(n).value_or(0u));
                }

                if (const u32 arr = doc.find_child(varObj, kVarDefault);
                    arr != data_node::Invalid && doc.children_count(arr) == 4)
                {
                    u32 i = 0;
                    for (const u32 elem : doc.children(arr))
                    {
                        if (i < 4)
                        {
                            var.defaultValue.data[i++] = doc.read_f32(elem).value_or(0.f);
                        }
                    }
                }

                if (!var.id.is_nil())
                {
                    system.variables.push_back(std::move(var));
                }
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
