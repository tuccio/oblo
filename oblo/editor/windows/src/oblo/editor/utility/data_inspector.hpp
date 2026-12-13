#pragma once

#include <oblo/core/deque.hpp>
#include <oblo/core/overload.hpp>
#include <oblo/editor/ui/property_table.hpp>
#include <oblo/math/mat4.hpp>
#include <oblo/math/quaternion.hpp>
#include <oblo/math/vec2.hpp>
#include <oblo/math/vec3.hpp>
#include <oblo/math/vec4.hpp>
#include <oblo/properties/attributes.hpp>
#include <oblo/properties/property_kind.hpp>
#include <oblo/properties/property_registry.hpp>
#include <oblo/properties/property_tree.hpp>
#include <oblo/properties/property_value_wrapper.hpp>
#include <oblo/properties/visit.hpp>
#include <oblo/reflection/attributes/human_readable.hpp>
#include <oblo/reflection/concepts/resource_type.hpp>
#include <oblo/reflection/reflection_registry.hpp>
#include <oblo/ui/ui.hpp>

namespace oblo
{
    struct linear_color_tag;
}

namespace oblo::editor
{
    class data_inspector
    {
    public:
        void init(const reflection::reflection_registry* reflection, artifact_picker* picker)
        {
            m_reflection = reflection;
            m_artifactPicker = picker;
        }

        void begin()
        {
            m_stringBuffers.clear();
        }

        void end() {}

        bool build_property_table(const property_tree& tree, byte* const data)
        {
            bool modified = false;

            byte* ptr = data;

            usize nextStringBufferIdx = 0;

            if (property_table::begin())
            {
                buffered_array<usize, 8> arrayIndices;

                string_builder nameBuilder;

                visit(tree,
                    overload{
                        [this, &ptr, &tree, &modified, &nameBuilder, &arrayIndices](const property_node& node,
                            const property_node_start)
                        {
                            ptr += node.offset;

                            create_property_path(nameBuilder.clear(), tree, node, arrayIndices);

                            if (node.type == get_type_id<vec3>())
                            {
                                if (find_attribute<linear_color_tag>(tree, node))
                                {
                                    modified |= build_linear_color_editor(node, ptr, nameBuilder.c_str());
                                    return visit_result::sibling;
                                }

                                modified |= build_vec3_editor(node, ptr, nameBuilder.c_str());
                                return visit_result::sibling;
                            }

                            if (node.type == get_type_id<quaternion>())
                            {
                                modified |= build_quaternion_editor(node, ptr, nameBuilder.c_str());
                                return visit_result::sibling;
                            }

                            if (node.type == get_type_id<mat4>())
                            {
                                auto* const v = new (ptr) mat4;
                                modified |=
                                    property_table::add(int(hash_mix(node.offset, 0)), nameBuilder.c_str(), *v);
                                return visit_result::sibling;
                            }

                            if (node.type == get_type_id<radians>())
                            {
                                auto* const r = new (ptr) radians;
                                modified |=
                                    property_table::add(int(hash_mix(node.offset, 0)), nameBuilder.c_str(), *r);
                                return visit_result::sibling;
                            }

                            if (node.type == get_type_id<degrees>())
                            {
                                auto* const r = new (ptr) degrees;
                                modified |=
                                    property_table::add(int(hash_mix(node.offset, 0)), nameBuilder.c_str(), *r);
                                return visit_result::sibling;
                            }

                            // Just for the purpose of inspecting values
                            if (node.type.name.starts_with("oblo::handle"))
                            {
                                const reflection::type_handle typeHandle = m_reflection->find_type(node.type);

                                if (typeHandle)
                                {
                                    const reflection::type_data typeData = m_reflection->get_type_data(typeHandle);

                                    union {
                                        u32 u32;
                                        u64 u64;
                                    } value;

                                    switch (typeData.size)
                                    {
                                    case sizeof(u32):
                                        std::memcpy(&value.u32, ptr, sizeof(u32));

                                        if (auto* const uiCtx = property_table::get_ui_context())
                                        {
                                            uiCtx->begin_disabled();
                                        }

                                        property_table::add(int(hash_mix(node.offset, 0)),
                                            nameBuilder.c_str(),
                                            value.u32);

                                        if (auto* const uiCtx = property_table::get_ui_context())
                                        {
                                            uiCtx->end_disabled();
                                        }

                                        return visit_result::sibling;

                                    case sizeof(u64):
                                        std::memcpy(&value.u64, ptr, sizeof(u64));

                                        if (auto* const uiCtx = property_table::get_ui_context())
                                        {
                                            uiCtx->begin_disabled();
                                        }

                                        property_table::add(int(hash_mix(node.offset, 0)),
                                            nameBuilder.c_str(),
                                            value.u64);

                                        if (auto* const uiCtx = property_table::get_ui_context())
                                        {
                                            uiCtx->end_disabled();
                                        }

                                        return visit_result::sibling;
                                    }
                                }
                            }

                            return visit_result::recurse;
                        },
                        [&ptr](const property_node& node, const property_node_finish) { ptr -= node.offset; },
                        [&ptr,
                            &arrayIndices](const property_node& node, const property_array& array, auto&& visitElement)
                        {
                            byte* const parentPtr = ptr;
                            byte* const arrayPtr = parentPtr + node.offset;

                            const usize arraySize = array.size(arrayPtr);

                            arrayIndices.emplace_back();

                            for (u32 i = 0; i < arraySize; ++i)
                            {
                                byte* const elementPtr = static_cast<byte*>(array.at(arrayPtr, i));
                                ptr = elementPtr;

                                arrayIndices.back() = i;

                                if (auto* const uiCtx = property_table::get_ui_context())
                                {
                                    uiCtx->push_id(u32(hash_mix(node.offset, i)));
                                    visitElement();
                                    uiCtx->pop_id();
                                }
                                else
                                {
                                    visitElement();
                                }
                            }

                            arrayIndices.pop_back();

                            ptr = parentPtr;

                            return visit_result::sibling;
                        },
                        [this, &ptr, &tree, &modified, &nextStringBufferIdx](const property& property)
                        {
                            const auto makeId = [&property]() -> property_table::id_t
                            {
                                struct hash_data
                                {
                                    u32 stackTop;
                                    u32 offset;
                                    u32 parent;
                                };

                                const hash_data h{
                                    .stackTop = u32(property.offset ^ property.parent),
                                    .offset = property.offset,
                                    .parent = property.parent,
                                };

                                return std::bit_cast<property_table::id_t>(hash_xxh32(&h, sizeof(h)));
                            };

                            byte* const propertyPtr = ptr + property.offset;

                            if (property.isEnum)
                            {
                                modified |= property_table::add_enum(makeId(),
                                    property.name,
                                    propertyPtr,
                                    property.type,
                                    *m_reflection);

                                return visit_result::recurse;
                            }
                            else if (find_attribute<reflection::human_readable_bytes>(tree, property))
                            {
                                usize bytes = 0;

                                switch (property.kind)
                                {

                                case property_kind::i32:
                                    bytes = narrow_cast<usize>(*new (propertyPtr) i32);
                                    break;

                                case property_kind::i64:
                                    bytes = narrow_cast<usize>(*new (propertyPtr) i64);
                                    break;

                                case property_kind::u32:
                                    bytes = narrow_cast<usize>(*new (propertyPtr) u32);
                                    break;

                                case property_kind::u64:
                                    bytes = narrow_cast<usize>(*new (propertyPtr) u64);
                                    break;

                                default:
                                    OBLO_ASSERT(false);
                                    break;
                                };

                                modified |=
                                    property_table::add_human_readable_bytes(makeId(), property.name, bytes);

                                return visit_result::recurse;
                            }

                            switch (property.kind)
                            {
                            case property_kind::f32:
                                modified |= property_table::add(makeId(), property.name, *new (propertyPtr) f32);
                                break;

                            case property_kind::i32:
                                modified |= property_table::add(makeId(), property.name, *new (propertyPtr) i32);
                                break;

                            case property_kind::i64:
                                modified |= property_table::add(makeId(), property.name, *new (propertyPtr) i64);
                                break;

                            case property_kind::u32:
                                modified |= property_table::add(makeId(), property.name, *new (propertyPtr) u32);
                                break;

                            case property_kind::u64:
                                modified |= property_table::add(makeId(), property.name, *new (propertyPtr) u64);
                                break;

                            case property_kind::boolean:
                                modified |= property_table::add(makeId(), property.name, *new (propertyPtr) bool);
                                break;

                            case property_kind::uuid: {
                                const auto parentType = m_reflection->find_type(tree.nodes[property.parent].type);

                                if (const auto resourceRef =
                                        m_reflection->find_concept<reflection::resource_type>(parentType);
                                    m_artifactPicker && resourceRef)
                                {
                                    modified |= property_table::add(makeId(),
                                        tree.nodes[property.parent].name,
                                        *new (propertyPtr) uuid,
                                        *m_artifactPicker,
                                        resourceRef->typeUuid);
                                }
                                else
                                {
                                    modified |=
                                        property_table::add(makeId(), property.name, *new (propertyPtr) uuid);
                                }
                            }

                            break;

                            case property_kind::string: {
                                property_value_wrapper srcWrapper;
                                srcWrapper.assign_from(property.kind, propertyPtr);
                                const auto src = srcWrapper.get_string();

                                if (nextStringBufferIdx >= m_stringBuffers.size())
                                {
                                    m_stringBuffers.resize(nextStringBufferIdx + 1);
                                }

                                auto& stringBuffer = m_stringBuffers[nextStringBufferIdx];
                                ++nextStringBufferIdx;

                                const auto numChars = min(src.size(), sizeof(string_buffer) - 1);
                                std::memcpy(stringBuffer.buffer, src.data(), numChars);
                                stringBuffer.buffer[numChars] = '\0';

                                modified |= property_table::add_input_text(makeId(),
                                    property.name,
                                    stringBuffer.buffer,
                                    sizeof(string_buffer));

                                if (modified)
                                {
                                    property_value_wrapper inputTextWrapper{string_view{stringBuffer.buffer}};
                                    inputTextWrapper.assign_to(property.kind, propertyPtr);
                                }

                                break;
                            }

                            default:
                                property_table::add_empty(property.name);
                                break;
                            }

                            return visit_result::recurse;
                        },
                    });

                property_table::end();
            }

            return modified;
        }

    private:
        bool build_quaternion_editor(const property_node& node, std::byte* const data, const char* name)
        {
            auto* const q = new (data) quaternion;
            return property_table::add(int(hash_mix(node.offset, 0)), name, *q);
        }

        bool build_vec3_editor(const property_node& node, std::byte* const data, const char* name)
        {
            auto* const v = new (data) vec3;
            return property_table::add(int(hash_mix(node.offset, 0)), name, *v);
        }

        bool build_linear_color_editor(const property_node& node, std::byte* const data, const char* name)
        {
            auto* const v = new (data) vec3;
            return property_table::add_color(int(hash_mix(node.offset, 0)), name, *v);
        }

    private:
        struct string_buffer
        {
            char buffer[256];
        };

    private:
        const reflection::reflection_registry* m_reflection{};
        artifact_picker* m_artifactPicker{};
        deque<string_buffer> m_stringBuffers;
    };
}