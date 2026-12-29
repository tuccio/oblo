#pragma once

#include <oblo/core/deque.hpp>
#include <oblo/core/overload.hpp>
#include <oblo/core/string/string.hpp>
#include <oblo/editor/services/scene_undo.hpp>
#include <oblo/editor/ui/property_table.hpp>
#include <oblo/math/mat4.hpp>
#include <oblo/math/quaternion.hpp>
#include <oblo/math/vec2.hpp>
#include <oblo/math/vec3.hpp>
#include <oblo/math/vec3u.hpp>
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

        void end()
        {
            // Flush any pending drag edit when the mouse button is released.
            if (m_hasPendingEdit && !m_pendingIsString)
            {
                auto* const uiCtx = property_table::get_ui_context();
                if (!uiCtx || !uiCtx->mouse_down_this_frame(mouse_key::left))
                {
                    flush_pending_edit();
                }
            }
        }

        void set_undo_targets(undo_stack* undoStack, scene_undo_context* undoCtx)
        {
            m_undoStack = undoStack;
            m_undoCtx = undoCtx;
        }

        void set_current_target(ecs::entity entity, ecs::component_type componentType)
        {
            m_currentEntity = entity;
            m_currentComponentType = componentType;
        }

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
                        [this, &data, &ptr, &tree, &modified, &nameBuilder, &arrayIndices](const property_node& node,
                            const property_node_start)
                        {
                            ptr += node.offset;

                            create_property_path(nameBuilder.clear(), tree, node, arrayIndices);

                            if (node.type == get_type_id<vec3>())
                            {
                                vec3 before = *reinterpret_cast<vec3*>(ptr);
                                bool changed = false;
                                if (find_attribute<linear_color_tag>(tree, node))
                                {
                                    changed = build_linear_color_editor(node, ptr, nameBuilder.c_str());
                                }
                                else
                                {
                                    changed = build_vec3_editor(node, ptr, nameBuilder.c_str());
                                }
                                if (changed)
                                {
                                    modified = true;
                                    record_edit(usize(ptr - data),
                                        property_edit_command::value_data{
                                            .kind = property_edit_command::value_kind::vec3_value,
                                            .v3 = before,
                                        },
                                        property_edit_command::value_data{
                                            .kind = property_edit_command::value_kind::vec3_value,
                                            .v3 = *reinterpret_cast<vec3*>(ptr),
                                        },
                                        nameBuilder.view());
                                }
                                return visit_result::sibling;
                            }

                            if (node.type == get_type_id<vec3u>())
                            {
                                vec3u before = *reinterpret_cast<vec3u*>(ptr);
                                if (build_vec3u_editor(node, ptr, nameBuilder.c_str()))
                                {
                                    modified = true;
                                    record_edit(usize(ptr - data),
                                        property_edit_command::value_data{
                                            .kind = property_edit_command::value_kind::vec3u_value,
                                            .v3u = before,
                                        },
                                        property_edit_command::value_data{
                                            .kind = property_edit_command::value_kind::vec3u_value,
                                            .v3u = *reinterpret_cast<vec3u*>(ptr),
                                        },
                                        nameBuilder.view());
                                }
                                return visit_result::sibling;
                            }

                            if (node.type == get_type_id<quaternion>())
                            {
                                quaternion before = *reinterpret_cast<quaternion*>(ptr);
                                if (build_quaternion_editor(node, ptr, nameBuilder.c_str()))
                                {
                                    modified = true;
                                    record_edit(usize(ptr - data),
                                        property_edit_command::value_data{
                                            .kind = property_edit_command::value_kind::quaternion_value,
                                            .q = before,
                                        },
                                        property_edit_command::value_data{
                                            .kind = property_edit_command::value_kind::quaternion_value,
                                            .q = *reinterpret_cast<quaternion*>(ptr),
                                        },
                                        nameBuilder.view());
                                }
                                return visit_result::sibling;
                            }

                            if (node.type == get_type_id<mat4>())
                            {
                                auto* const v = new (ptr) mat4;
                                mat4 before = *v;
                                if (property_table::add(int(hash_mix(node.offset, 0)), nameBuilder.c_str(), *v))
                                {
                                    modified = true;
                                    record_edit(usize(ptr - data),
                                        property_edit_command::value_data{
                                            .kind = property_edit_command::value_kind::mat4_value,
                                            .m4 = before,
                                        },
                                        property_edit_command::value_data{
                                            .kind = property_edit_command::value_kind::mat4_value,
                                            .m4 = *v,
                                        },
                                        nameBuilder.view());
                                }
                                return visit_result::sibling;
                            }

                            if (node.type == get_type_id<radians>())
                            {
                                auto* const r = new (ptr) radians;
                                f32 before = r->value;
                                if (property_table::add(int(hash_mix(node.offset, 0)), nameBuilder.c_str(), *r))
                                {
                                    modified = true;
                                    record_edit(usize(ptr - data),
                                        make_leaf(property_kind::f32, property_value_wrapper{before}),
                                        make_leaf(property_kind::f32, property_value_wrapper{r->value}),
                                        nameBuilder.view());
                                }
                                return visit_result::sibling;
                            }

                            if (node.type == get_type_id<degrees>())
                            {
                                auto* const r = new (ptr) degrees;
                                f32 before = r->value;
                                if (property_table::add(int(hash_mix(node.offset, 0)), nameBuilder.c_str(), *r))
                                {
                                    modified = true;
                                    record_edit(usize(ptr - data),
                                        make_leaf(property_kind::f32, property_value_wrapper{before}),
                                        make_leaf(property_kind::f32, property_value_wrapper{r->value}),
                                        nameBuilder.view());
                                }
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
                        [this, &data, &ptr, &tree, &modified, &nextStringBufferIdx](const property& property)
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
                            const usize byteOffset = usize(propertyPtr - data);

                            if (property.isEnum)
                            {
                                const auto typeHandle = m_reflection->find_type(property.type);
                                const u32 enumSize = typeHandle
                                    ? u32(min<usize>(m_reflection->get_type_data(typeHandle).size, sizeof(u64)))
                                    : 0u;
                                u64 beforeEnum{};
                                if (enumSize > 0)
                                {
                                    std::memcpy(&beforeEnum, propertyPtr, enumSize);
                                }

                                if (property_table::add_enum(makeId(),
                                        property.name,
                                        propertyPtr,
                                        property.type,
                                        *m_reflection))
                                {
                                    modified = true;
                                    u64 afterEnum{};
                                    if (enumSize > 0)
                                    {
                                        std::memcpy(&afterEnum, propertyPtr, enumSize);
                                        record_edit(byteOffset,
                                            property_edit_command::value_data{
                                                .kind = property_edit_command::value_kind::raw_enum,
                                                .enumBytes = beforeEnum,
                                                .enumSize = enumSize,
                                            },
                                            property_edit_command::value_data{
                                                .kind = property_edit_command::value_kind::raw_enum,
                                                .enumBytes = afterEnum,
                                                .enumSize = enumSize,
                                            },
                                            property.name);
                                    }
                                }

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

                                modified |= property_table::add_human_readable_bytes(makeId(), property.name, bytes);

                                return visit_result::recurse;
                            }

                            auto captureLeaf = [&](property_kind kind)
                            {
                                property_value_wrapper w;
                                w.assign_from(kind, propertyPtr);
                                return make_leaf(kind, w);
                            };

                            switch (property.kind)
                            {
                            case property_kind::f32: {
                                const auto before = captureLeaf(property.kind);
                                if (property_table::add(makeId(), property.name, *new (propertyPtr) f32))
                                {
                                    modified = true;
                                    record_edit(byteOffset, before, captureLeaf(property.kind), property.name);
                                }
                                break;
                            }

                            case property_kind::i32: {
                                const auto before = captureLeaf(property.kind);
                                if (property_table::add(makeId(), property.name, *new (propertyPtr) i32))
                                {
                                    modified = true;
                                    record_edit(byteOffset, before, captureLeaf(property.kind), property.name);
                                }
                                break;
                            }

                            case property_kind::i64: {
                                const auto before = captureLeaf(property.kind);
                                if (property_table::add(makeId(), property.name, *new (propertyPtr) i64))
                                {
                                    modified = true;
                                    record_edit(byteOffset, before, captureLeaf(property.kind), property.name);
                                }
                                break;
                            }

                            case property_kind::u32: {
                                const auto before = captureLeaf(property.kind);
                                if (property_table::add(makeId(), property.name, *new (propertyPtr) u32))
                                {
                                    modified = true;
                                    record_edit(byteOffset, before, captureLeaf(property.kind), property.name);
                                }
                                break;
                            }

                            case property_kind::u64: {
                                const auto before = captureLeaf(property.kind);
                                if (property_table::add(makeId(), property.name, *new (propertyPtr) u64))
                                {
                                    modified = true;
                                    record_edit(byteOffset, before, captureLeaf(property.kind), property.name);
                                }
                                break;
                            }

                            case property_kind::boolean: {
                                const auto before = captureLeaf(property.kind);
                                if (property_table::add(makeId(), property.name, *new (propertyPtr) bool))
                                {
                                    modified = true;
                                    record_edit(byteOffset, before, captureLeaf(property.kind), property.name);
                                }
                                break;
                            }

                            case property_kind::uuid: {
                                const auto before = captureLeaf(property.kind);
                                const auto parentType = m_reflection->find_type(tree.nodes[property.parent].type);
                                bool changed = false;

                                if (const auto resourceRef =
                                        m_reflection->find_concept<reflection::resource_type>(parentType);
                                    m_artifactPicker && resourceRef)
                                {
                                    changed = property_table::add(makeId(),
                                        tree.nodes[property.parent].name,
                                        *new (propertyPtr) uuid,
                                        *m_artifactPicker,
                                        resourceRef->typeUuid);
                                }
                                else
                                {
                                    changed = property_table::add(makeId(), property.name, *new (propertyPtr) uuid);
                                }

                                if (changed)
                                {
                                    modified = true;
                                    record_edit(byteOffset, before, captureLeaf(property.kind), property.name);
                                }
                            }

                            break;

                            case property_kind::string: {
                                property_value_wrapper srcWrapper;
                                srcWrapper.assign_from(property.kind, propertyPtr);
                                const auto src = srcWrapper.get_string();
                                const string beforeStr{src};

                                if (nextStringBufferIdx >= m_stringBuffers.size())
                                {
                                    m_stringBuffers.resize(nextStringBufferIdx + 1);
                                }

                                auto& stringBuffer = m_stringBuffers[nextStringBufferIdx];
                                ++nextStringBufferIdx;

                                u32 numChars = u32(min(src.size(), sizeof(string_buffer)));
                                std::memcpy(stringBuffer.buffer, src.data(), numChars);

                                const ui::text_input_result textInputResult = property_table::add_input_text(makeId(),
                                    property.name,
                                    stringBuffer.buffer,
                                    numChars,
                                    u32(sizeof(string_buffer)));

                                if (textInputResult.changed)
                                {
                                    modified = true;
                                    const string_view afterView{stringBuffer.buffer, numChars};
                                    property_value_wrapper inputTextWrapper{afterView};
                                    inputTextWrapper.assign_to(property.kind, propertyPtr);

                                    record_edit(byteOffset,
                                        property_edit_command::value_data{
                                            .kind = property_edit_command::value_kind::string_value,
                                            .propKind = property.kind,
                                            .str = beforeStr,
                                        },
                                        property_edit_command::value_data{
                                            .kind = property_edit_command::value_kind::string_value,
                                            .propKind = property.kind,
                                            .str = string{afterView},
                                        },
                                        property.name,
                                        true);
                                }
                                else if (textInputResult.submitted)
                                {
                                    if (m_hasPendingEdit && m_pendingIsString && m_pendingEntity == m_currentEntity &&
                                        m_pendingComponentType == m_currentComponentType &&
                                        m_pendingOffset == byteOffset)
                                    {
                                        flush_pending_edit();
                                    }
                                }
                                else if (textInputResult.cancelled)
                                {
                                    if (m_hasPendingEdit && m_pendingIsString && m_pendingEntity == m_currentEntity &&
                                        m_pendingComponentType == m_currentComponentType &&
                                        m_pendingOffset == byteOffset)
                                    {
                                        const string_view origView = m_pendingBefore.str.as<string_view>();
                                        property_value_wrapper origWrapper{origView};
                                        origWrapper.assign_to(property.kind, propertyPtr);
                                        modified = true;
                                        discard_pending_edit();
                                    }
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

        bool build_vec3u_editor(const property_node& node, std::byte* const data, const char* name)
        {
            auto* const v = new (data) vec3u;
            return property_table::add(int(hash_mix(node.offset, 0)), name, *v);
        }

        bool build_linear_color_editor(const property_node& node, std::byte* const data, const char* name)
        {
            auto* const v = new (data) vec3;
            return property_table::add_color(int(hash_mix(node.offset, 0)), name, *v);
        }

    private:
        static property_edit_command::value_data make_leaf(property_kind kind, property_value_wrapper value)
        {
            return property_edit_command::value_data{
                .kind = property_edit_command::value_kind::leaf,
                .propKind = kind,
                .leaf = value,
            };
        }

        void record_edit(usize byteOffset,
            property_edit_command::value_data before,
            property_edit_command::value_data after,
            string_view propertyName,
            bool isString = false)
        {
            if (!m_undoStack || !m_undoCtx || !m_currentEntity)
            {
                return;
            }

            if (m_hasPendingEdit && m_pendingEntity == m_currentEntity &&
                m_pendingComponentType == m_currentComponentType && m_pendingOffset == byteOffset)
            {
                m_pendingAfter = std::move(after);
                return;
            }

            flush_pending_edit();

            string_builder sb;
            sb.format("Edit {}", propertyName);

            m_hasPendingEdit = true;
            m_pendingIsString = isString;
            m_pendingEntity = m_currentEntity;
            m_pendingComponentType = m_currentComponentType;
            m_pendingOffset = byteOffset;
            m_pendingBefore = std::move(before);
            m_pendingAfter = std::move(after);
            m_pendingDescription = sb.view();

            if (!isString)
            {
                auto* const uiCtx = property_table::get_ui_context();
                if (!uiCtx || !uiCtx->mouse_down_this_frame(mouse_key::left))
                {
                    flush_pending_edit();
                }
            }
        }

        void discard_pending_edit()
        {
            m_hasPendingEdit = false;
            m_pendingIsString = false;
            m_pendingEntity = {};
            m_pendingComponentType = {};
            m_pendingOffset = 0;
            m_pendingDescription.clear();
        }

        void flush_pending_edit()
        {
            if (!m_hasPendingEdit)
            {
                return;
            }

            if (m_undoStack && m_undoCtx)
            {
                m_undoStack->push_executed(allocate_unique<property_edit_command>(*m_undoCtx,
                    m_pendingEntity,
                    m_pendingComponentType,
                    m_pendingOffset,
                    std::move(m_pendingBefore),
                    std::move(m_pendingAfter),
                    m_pendingDescription));
            }

            discard_pending_edit();
        }

        struct string_buffer
        {
            char buffer[256];
        };

    private:
        const reflection::reflection_registry* m_reflection{};
        artifact_picker* m_artifactPicker{};
        undo_stack* m_undoStack{};
        scene_undo_context* m_undoCtx{};
        ecs::entity m_currentEntity{};
        ecs::component_type m_currentComponentType{};
        bool m_hasPendingEdit{};
        bool m_pendingIsString{};
        ecs::entity m_pendingEntity{};
        ecs::component_type m_pendingComponentType{};
        usize m_pendingOffset{};
        property_edit_command::value_data m_pendingBefore{};
        property_edit_command::value_data m_pendingAfter{};
        string m_pendingDescription;
        deque<string_buffer> m_stringBuffers;
    };
}