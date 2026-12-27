#include <oblo/particles/particle_nodes.hpp>

#include <oblo/ast/abstract_syntax_tree.hpp>
#include <oblo/core/allocation_helpers.hpp>
#include <oblo/math/vec4.hpp>
#include <oblo/nodes/common/ast_utils.hpp>
#include <oblo/nodes/common/binary_operators.hpp>
#include <oblo/nodes/common/constant_nodes.hpp>
#include <oblo/nodes/common/execution.hpp>
#include <oblo/nodes/common/fundamental_types.hpp>
#include <oblo/nodes/common/vec_nodes.hpp>
#include <oblo/nodes/common/zero_properties_node.hpp>
#include <oblo/nodes/node_descriptor.hpp>
#include <oblo/nodes/node_graph_registry.hpp>

namespace oblo::particle_nodes
{
    namespace
    {
        h32<ast_node> make_particle_field(abstract_syntax_tree& ast, h32<ast_node> parent, hashed_string_view field)
        {
            const h32<ast_node> member = ast.add_node(parent, ast_member_access{.member = field});
            ast.add_node(member, ast_variable_reference{.name = "p"_hsv});
            return member;
        }

        void emit_particle_assign(
            abstract_syntax_tree& ast, h32<ast_node> parent, hashed_string_view field, h32<ast_node> valueExpr)
        {
            const h32<ast_node> assign = ast.add_node(parent, ast_assignment{});
            make_particle_field(ast, assign, field);
            ast.reparent(valueExpr, assign);
        }

        h32<ast_node> make_params_field(abstract_syntax_tree& ast, h32<ast_node> parent, hashed_string_view field)
        {
            const h32<ast_node> member = ast.add_node(parent, ast_member_access{.member = field});
            ast.add_node(member, ast_variable_reference{.name = "params"_hsv});
            return member;
        }

        class particle_event_node final : public zero_properties_node
        {
        public:
            explicit particle_event_node(uuid outPinId, cstring_view outPinName) :
                m_outPinId{outPinId}, m_outPinName{outPinName}
            {
            }

            void on_create(const node_graph_context& g) override
            {
                const h32 outPin = g.add_out_pin({
                    .id = m_outPinId,
                    .name = string{m_outPinName},
                });
                g.set_deduced_type(outPin, get_node_primitive_type_id<node_primitive_kind::execution>());
            }

            void on_input_change(const node_graph_context&) override {}

            bool generate(const node_graph_context&,
                abstract_syntax_tree&,
                h32<ast_node>,
                const span<const h32<ast_node>>,
                dynamic_array<h32<ast_node>>& outputs) const override
            {
                add_node_execution_ast_node(outputs);
                return true;
            }

        private:
            uuid m_outPinId;
            cstring_view m_outPinName;
        };

        class init_particle_node final : public zero_properties_node
        {
        public:
            struct field_pin
            {
                uuid pinId;
                cstring_view displayName;
                hashed_string_view fieldName;
                node_primitive_kind kind;
            };

            static constexpr field_pin kFields[] = {
                {"b7af97fe-71eb-4bf8-9f9c-907efd09278e"_uuid, "Position", "position"_hsv, node_primitive_kind::vec3},
                {"2f04df06-ecc5-4a7d-8300-41b0dac77902"_uuid, "Velocity", "velocity"_hsv, node_primitive_kind::vec3},
                {"7f9989ee-80f1-4de9-825e-cbed486aacd1"_uuid, "Lifetime", "lifetime"_hsv, node_primitive_kind::f32},
                {"7b9a9d11-8781-4b44-8b1f-73b5f813470c"_uuid, "Size", "size"_hsv, node_primitive_kind::f32},
                {"350b76cb-c8b0-4fbf-9df7-ecc509303011"_uuid, "Color", "color"_hsv, node_primitive_kind::vec4},
                {"efbc1bb3-879d-4ad5-8f5e-d679dccda584"_uuid, "Rotation", "rotation"_hsv, node_primitive_kind::f32},
                {"3613d3f3-24dc-4ee9-8727-c63b5cd0c5f2"_uuid, "Emissive", "emissive"_hsv, node_primitive_kind::f32},
            };

            void on_create(const node_graph_context& g) override
            {
                add_node_execution_pins(g, true, true);

                for (const auto& f : kFields)
                {
                    const h32 pin = g.add_in_pin({
                        .id = f.pinId,
                        .name = string{f.displayName},
                    });

                    switch (f.kind)
                    {
                    case node_primitive_kind::f32:
                        g.set_deduced_type(pin, get_node_primitive_type_id<node_primitive_kind::f32>());
                        break;
                    case node_primitive_kind::vec3:
                        g.set_deduced_type(pin, get_node_primitive_type_id<node_primitive_kind::vec3>());
                        break;
                    case node_primitive_kind::vec4:
                        g.set_deduced_type(pin, get_node_primitive_type_id<node_primitive_kind::vec4>());
                        break;
                    default:
                        break;
                    }
                }
            }

            void on_input_change(const node_graph_context&) override {}

            bool generate(const node_graph_context&,
                abstract_syntax_tree& ast,
                h32<ast_node> parent,
                const span<const h32<ast_node>> inputs,
                dynamic_array<h32<ast_node>>& outputs) const override
            {
                // inputs[0] is execution pin
                for (usize i = 0; i < sizeof(kFields) / sizeof(kFields[0]); ++i)
                {
                    const usize inputIndex = i + 1;
                    if (inputIndex < inputs.size() && inputs[inputIndex])
                    {
                        emit_particle_assign(ast, parent, kFields[i].fieldName, inputs[inputIndex]);
                    }
                }

                add_node_execution_ast_node(outputs);
                return true;
            }
        };

        class get_attribute_node final : public zero_properties_node
        {
        public:
            get_attribute_node(hashed_string_view fieldName, uuid typeId, uuid outPinId, cstring_view outPinName) :
                m_fieldName{fieldName}, m_typeId{typeId}, m_outPinId{outPinId}, m_outPinName{outPinName}
            {
            }

            void on_create(const node_graph_context& g) override
            {
                const h32 outPin = g.add_out_pin({
                    .id = m_outPinId,
                    .name = string{m_outPinName},
                });
                g.set_deduced_type(outPin, m_typeId);
            }

            void on_input_change(const node_graph_context&) override {}

            bool generate(const node_graph_context&,
                abstract_syntax_tree& ast,
                h32<ast_node> parent,
                const span<const h32<ast_node>>,
                dynamic_array<h32<ast_node>>& outputs) const override
            {
                outputs.emplace_back(make_particle_field(ast, parent, m_fieldName));
                return true;
            }

        private:
            hashed_string_view m_fieldName;
            uuid m_typeId;
            uuid m_outPinId;
            cstring_view m_outPinName;
        };

        class get_normalized_age_node final : public zero_properties_node
        {
        public:
            void on_create(const node_graph_context& g) override
            {
                const h32 outPin = g.add_out_pin({
                    .id = "52f686aa-990b-437e-841c-438875e5b319"_uuid,
                    .name = "Normalized Age",
                });
                g.set_deduced_type(outPin, get_node_primitive_type_id<node_primitive_kind::f32>());
            }

            void on_input_change(const node_graph_context&) override {}

            bool generate(const node_graph_context&,
                abstract_syntax_tree& ast,
                h32<ast_node> parent,
                const span<const h32<ast_node>>,
                dynamic_array<h32<ast_node>>& outputs) const override
            {
                const h32<ast_node> div =
                    ast.add_node(parent, ast_binary_operator{.op = ast_binary_operator_kind::div_f32});
                make_particle_field(ast, div, "age"_hsv);
                make_particle_field(ast, div, "lifetime"_hsv);
                outputs.emplace_back(div);
                return true;
            }
        };

        class set_attribute_node final : public zero_properties_node
        {
        public:
            set_attribute_node(hashed_string_view fieldName,
                uuid typeId,
                node_primitive_kind kind,
                uuid inPinId,
                cstring_view inPinName) :
                m_fieldName{fieldName}, m_typeId{typeId}, m_kind{kind}, m_inPinId{inPinId}, m_inPinName{inPinName}
            {
            }

            void on_create(const node_graph_context& g) override
            {
                add_node_execution_pins(g, true, true);
                const h32 inPin = g.add_in_pin({
                    .id = m_inPinId,
                    .name = string{m_inPinName},
                });
                g.set_deduced_type(inPin, m_typeId);
            }

            void on_input_change(const node_graph_context&) override {}

            bool generate(const node_graph_context&,
                abstract_syntax_tree& ast,
                h32<ast_node> parent,
                const span<const h32<ast_node>> inputs,
                dynamic_array<h32<ast_node>>& outputs) const override
            {
                const h32<ast_node> val = (inputs.size() >= 2 && inputs[1])
                    ? inputs[1]
                    : ast_utils::make_default_value_child(ast, parent, m_kind);
                emit_particle_assign(ast, parent, m_fieldName, val);
                add_node_execution_ast_node(outputs);
                return true;
            }

        private:
            hashed_string_view m_fieldName;
            uuid m_typeId;
            node_primitive_kind m_kind;
            uuid m_inPinId;
            cstring_view m_inPinName;
        };

        class add_gravity_node final : public zero_properties_node
        {
        public:
            void on_create(const node_graph_context& g) override
            {
                add_node_execution_pins(g, true, true);
                const h32 pin = g.add_in_pin({
                    .id = "5e43a3fc-8254-422c-a0a8-86984f0f8848"_uuid,
                    .name = "Gravity",
                });
                g.set_deduced_type(pin, get_node_primitive_type_id<node_primitive_kind::vec3>());
            }

            void on_input_change(const node_graph_context&) override {}

            bool generate(const node_graph_context&,
                abstract_syntax_tree& ast,
                h32<ast_node> parent,
                const span<const h32<ast_node>> inputs,
                dynamic_array<h32<ast_node>>& outputs) const override
            {
                // p.velocity = (p.velocity + (gravity * params.deltaTime));
                const h32<ast_node> assign = ast.add_node(parent, ast_assignment{});
                make_particle_field(ast, assign, "velocity"_hsv);

                const h32<ast_node> add =
                    ast.add_node(assign, ast_binary_operator{.op = ast_binary_operator_kind::add_vec3});
                make_particle_field(ast, add, "velocity"_hsv);

                const h32<ast_node> mul =
                    ast.add_node(add, ast_binary_operator{.op = ast_binary_operator_kind::mul_vec3});

                if (inputs.size() >= 2 && inputs[1])
                {
                    ast.reparent(inputs[1], mul);
                }
                else
                {
                    const h32<ast_node> gVec = ast.add_node(mul, ast_construct_type{.type = "vec3"_hsv});
                    ast.add_node(gVec, ast_f32_constant{.value = 0.f});
                    ast.add_node(gVec, ast_f32_constant{.value = -9.81f});
                    ast.add_node(gVec, ast_f32_constant{.value = 0.f});
                }

                make_params_field(ast, mul, "deltaTime"_hsv);
                add_node_execution_ast_node(outputs);
                return true;
            }
        };

        class apply_drag_node final : public zero_properties_node
        {
        public:
            void on_create(const node_graph_context& g) override
            {
                add_node_execution_pins(g, true, true);
                const h32 pin = g.add_in_pin({
                    .id = "866a5160-bcba-4757-8c4f-64a540b68fda"_uuid,
                    .name = "Drag",
                });
                g.set_deduced_type(pin, get_node_primitive_type_id<node_primitive_kind::f32>());
            }

            void on_input_change(const node_graph_context&) override {}

            bool generate(const node_graph_context&,
                abstract_syntax_tree& ast,
                h32<ast_node> parent,
                const span<const h32<ast_node>> inputs,
                dynamic_array<h32<ast_node>>& outputs) const override
            {
                // p.velocity = (p.velocity * max(0f, (1f - (drag * params.deltaTime))));
                const h32<ast_node> assign = ast.add_node(parent, ast_assignment{});
                make_particle_field(ast, assign, "velocity"_hsv);

                const h32<ast_node> mulVel =
                    ast.add_node(assign, ast_binary_operator{.op = ast_binary_operator_kind::mul_vec3});
                make_particle_field(ast, mulVel, "velocity"_hsv);

                const h32<ast_node> maxCall = ast.add_node(mulVel, ast_function_call{.name = "max"_hsv});
                ast.add_node(maxCall, ast_f32_constant{.value = 0.f});

                const h32<ast_node> sub =
                    ast.add_node(maxCall, ast_binary_operator{.op = ast_binary_operator_kind::sub_f32});
                ast.add_node(sub, ast_f32_constant{.value = 1.f});

                const h32<ast_node> mulDt =
                    ast.add_node(sub, ast_binary_operator{.op = ast_binary_operator_kind::mul_f32});

                if (inputs.size() >= 2 && inputs[1])
                {
                    ast.reparent(inputs[1], mulDt);
                }
                else
                {
                    ast.add_node(mulDt, ast_f32_constant{.value = 0.5f});
                }

                make_params_field(ast, mulDt, "deltaTime"_hsv);
                add_node_execution_ast_node(outputs);
                return true;
            }
        };

        class integrate_velocity_node final : public zero_properties_node
        {
        public:
            void on_create(const node_graph_context& g) override
            {
                add_node_execution_pins(g, true, true);
            }

            void on_input_change(const node_graph_context&) override {}

            bool generate(const node_graph_context&,
                abstract_syntax_tree& ast,
                h32<ast_node> parent,
                const span<const h32<ast_node>>,
                dynamic_array<h32<ast_node>>& outputs) const override
            {
                // p.position = (p.position + (p.velocity * params.deltaTime));
                const h32<ast_node> assign = ast.add_node(parent, ast_assignment{});
                make_particle_field(ast, assign, "position"_hsv);

                const h32<ast_node> add =
                    ast.add_node(assign, ast_binary_operator{.op = ast_binary_operator_kind::add_vec3});
                make_particle_field(ast, add, "position"_hsv);

                const h32<ast_node> mul =
                    ast.add_node(add, ast_binary_operator{.op = ast_binary_operator_kind::mul_vec3});
                make_particle_field(ast, mul, "velocity"_hsv);
                make_params_field(ast, mul, "deltaTime"_hsv);

                add_node_execution_ast_node(outputs);
                return true;
            }
        };

        class kill_particle_node final : public zero_properties_node
        {
        public:
            void on_create(const node_graph_context& g) override
            {
                add_node_execution_pins(g, true, true);
            }

            void on_input_change(const node_graph_context&) override {}

            bool generate(const node_graph_context&,
                abstract_syntax_tree& ast,
                h32<ast_node> parent,
                const span<const h32<ast_node>>,
                dynamic_array<h32<ast_node>>& outputs) const override
            {
                const h32<ast_node> assign = ast.add_node(parent, ast_assignment{});
                ast.add_node(assign, ast_variable_reference{.name = "alive"_hsv});
                ast.add_node(assign, ast_bool_constant{.value = false});
                ast.add_node(parent, ast_return_statement{});
                add_node_execution_ast_node(outputs);
                return true;
            }
        };

        class kill_if_node final : public zero_properties_node
        {
        public:
            void on_create(const node_graph_context& g) override
            {
                add_node_execution_pins(g, true, true);
                const h32 pin = g.add_in_pin({
                    .id = "69045e30-7978-482a-9d04-6b43477a42de"_uuid,
                    .name = "Condition",
                });
                g.set_deduced_type(pin, get_node_primitive_type_id<node_primitive_kind::boolean>());
            }

            void on_input_change(const node_graph_context&) override {}

            bool generate(const node_graph_context&,
                abstract_syntax_tree& ast,
                h32<ast_node> parent,
                const span<const h32<ast_node>> inputs,
                dynamic_array<h32<ast_node>>& outputs) const override
            {
                if (inputs.size() >= 2 && inputs[1])
                {
                    const h32<ast_node> ifStmt = ast.add_node(parent, ast_if_statement{});
                    ast.reparent(inputs[1], ifStmt);

                    const h32<ast_node> thenBlock = ast.add_node(ifStmt, ast_compound{});
                    const h32<ast_node> assign = ast.add_node(thenBlock, ast_assignment{});
                    ast.add_node(assign, ast_variable_reference{.name = "alive"_hsv});
                    ast.add_node(assign, ast_bool_constant{.value = false});
                    ast.add_node(thenBlock, ast_return_statement{});
                }

                add_node_execution_ast_node(outputs);
                return true;
            }
        };

        class param_input_node final : public zero_properties_node
        {
        public:
            param_input_node(hashed_string_view fieldName, uuid typeId, uuid outPinId, cstring_view outPinName) :
                m_fieldName{fieldName}, m_typeId{typeId}, m_outPinId{outPinId}, m_outPinName{outPinName}
            {
            }

            void on_create(const node_graph_context& g) override
            {
                const h32 outPin = g.add_out_pin({
                    .id = m_outPinId,
                    .name = string{m_outPinName},
                });
                g.set_deduced_type(outPin, m_typeId);
            }

            void on_input_change(const node_graph_context&) override {}

            bool generate(const node_graph_context&,
                abstract_syntax_tree& ast,
                h32<ast_node> parent,
                const span<const h32<ast_node>>,
                dynamic_array<h32<ast_node>>& outputs) const override
            {
                outputs.emplace_back(make_params_field(ast, parent, m_fieldName));
                return true;
            }

        private:
            hashed_string_view m_fieldName;
            uuid m_typeId;
            uuid m_outPinId;
            cstring_view m_outPinName;
        };

        class random_float_node final : public zero_properties_node
        {
        public:
            void on_create(const node_graph_context& g) override
            {
                const h32 outPin = g.add_out_pin({
                    .id = "171093f5-6ab4-46ff-b0e7-a8e3287f3510"_uuid,
                    .name = "Value",
                });
                g.set_deduced_type(outPin, get_node_primitive_type_id<node_primitive_kind::f32>());
            }

            void on_input_change(const node_graph_context&) override {}

            bool generate(const node_graph_context&,
                abstract_syntax_tree& ast,
                h32<ast_node> parent,
                const span<const h32<ast_node>>,
                dynamic_array<h32<ast_node>>& outputs) const override
            {
                const h32<ast_node> call = ast.add_node(parent, ast_function_call{.name = "particle_rand_f32"_hsv});
                ast.add_node(call, ast_variable_reference{.name = "rng"_hsv});
                outputs.emplace_back(call);
                return true;
            }
        };

        class compare_f32_node final : public zero_properties_node
        {
        public:
            explicit compare_f32_node(ast_binary_operator_kind op) : m_op{op} {}

            void on_create(const node_graph_context& g) override
            {
                const h32 lhs = g.add_in_pin({
                    .id = "62dc67b1-be72-488c-98e4-02b7ece9feba"_uuid,
                    .name = "A",
                });
                const h32 rhs = g.add_in_pin({
                    .id = "394364ec-d36c-4b2a-9638-f0e84c87a7a2"_uuid,
                    .name = "B",
                });
                const h32 out = g.add_out_pin({
                    .id = "14d57ebf-8029-4328-b86f-5263b8e62e21"_uuid,
                    .name = "Result",
                });

                const uuid f32Id = get_node_primitive_type_id<node_primitive_kind::f32>();
                g.set_deduced_type(lhs, f32Id);
                g.set_deduced_type(rhs, f32Id);
                g.set_deduced_type(out, get_node_primitive_type_id<node_primitive_kind::boolean>());
            }

            void on_input_change(const node_graph_context&) override {}

            bool generate(const node_graph_context&,
                abstract_syntax_tree& ast,
                h32<ast_node> parent,
                const span<const h32<ast_node>> inputs,
                dynamic_array<h32<ast_node>>& outputs) const override
            {
                const h32<ast_node> cmp = ast.add_node(parent, ast_binary_operator{.op = m_op});

                if (inputs.size() >= 1 && inputs[0])
                {
                    ast.reparent(inputs[0], cmp);
                }
                else
                {
                    ast.add_node(cmp, ast_f32_constant{.value = 0.f});
                }

                if (inputs.size() >= 2 && inputs[1])
                {
                    ast.reparent(inputs[1], cmp);
                }
                else
                {
                    ast.add_node(cmp, ast_f32_constant{.value = 0.f});
                }

                outputs.emplace_back(cmp);
                return true;
            }

        private:
            ast_binary_operator_kind m_op;
        };

        class color_constant_node final : public node_interface
        {
        public:
            void on_create(const node_graph_context& g) override
            {
                const h32 outPin = g.add_out_pin({
                    .id = "be5dd169-e106-44bf-996f-ba64e6cb9328"_uuid,
                    .name = "rgba",
                });

                g.set_deduced_type(outPin, get_node_primitive_type_id<node_primitive_kind::vec4>());
            }

            void on_input_change(const node_graph_context&) override {}

            void fetch_properties_descriptors(dynamic_array<node_property_descriptor>& outDescriptors) const override
            {
                outDescriptors.push_back({
                    .name = "rgba",
                    .typeId = get_node_primitive_type_id<node_primitive_kind::vec4>(),
                    .hint = node_property_hint::color,
                });
            }

            void store(data_document& doc, u32 nodeIndex) const override
            {
                const u32 arr = doc.child_array(nodeIndex, "rgba"_hsv, 4);
                const auto range = doc.children(arr);
                auto it = range.begin();

                for (u32 i = 0; i < 4 && it != range.end(); ++i, ++it)
                {
                    doc.make_value(*it, property_value_wrapper{m_value[i]});
                }
            }

            void load(const data_document& doc, u32 nodeIndex) override
            {
                const u32 arr = doc.find_child(nodeIndex, "rgba"_hsv);

                if (doc.is_array(arr) && doc.children_count(arr) == 4)
                {
                    const auto range = doc.children(arr);
                    auto it = range.begin();

                    for (u32 i = 0; i < 4 && it != range.end(); ++i, ++it)
                    {
                        m_value[i] = doc.read_f32(*it).value_or(i == 3 ? 1.f : 0.f);
                    }
                }
            }

            bool generate(const node_graph_context&,
                abstract_syntax_tree& ast,
                h32<ast_node> parent,
                const span<const h32<ast_node>>,
                dynamic_array<h32<ast_node>>& outputs) const override
            {
                const h32 rgba = ast.add_node(parent, ast_construct_type{.type = "vec4"_hsv});

                for (u32 i = 0; i < 4; ++i)
                {
                    ast.add_node(ast.add_node(rgba, ast_function_argument{}), ast_f32_constant{.value = m_value[i]});
                }

                outputs.emplace_back(rgba);
                return true;
            }

        private:
            vec4 m_value{1.f, 1.f, 1.f, 1.f};
        };

        class make_vec4_node final : public zero_properties_node
        {
        public:
            void on_create(const node_graph_context& g) override
            {
                constexpr uuid pinIds[4] = {
                    "3ed9d3e3-a856-41e1-acc9-bc4b0dae397c"_uuid,
                    "50f1c2c1-114d-4531-8042-af607bcac8ef"_uuid,
                    "af091e1d-fa94-4e40-bd01-f92d450b685b"_uuid,
                    "7f3b45ba-4850-4982-ac28-eea8f017ab30"_uuid,
                };
                constexpr cstring_view pinNames[4] = {"x", "y", "z", "w"};

                const uuid f32Id = get_node_primitive_type_id<node_primitive_kind::f32>();

                for (u32 i = 0; i < 4; ++i)
                {
                    const h32 inPin = g.add_in_pin({
                        .id = pinIds[i],
                        .name = string{pinNames[i]},
                    });
                    g.set_deduced_type(inPin, f32Id);
                }

                const h32 outPin = g.add_out_pin({
                    .id = "cec3cdd0-961c-45da-be88-1843463a9436"_uuid,
                    .name = "xyzw",
                });
                g.set_deduced_type(outPin, get_node_primitive_type_id<node_primitive_kind::vec4>());
            }

            void on_input_change(const node_graph_context&) override {}

            bool generate(const node_graph_context&,
                abstract_syntax_tree& ast,
                h32<ast_node> parent,
                const span<const h32<ast_node>> inputs,
                dynamic_array<h32<ast_node>>& outputs) const override
            {
                const h32 out = ast.add_node(parent, ast_construct_type{.type = "vec4"_hsv});

                for (u32 i = 0; i < 4; ++i)
                {
                    const h32 arg = ast.add_node(out, ast_function_argument{});

                    if (i < inputs.size() && inputs[i])
                    {
                        ast.reparent(inputs[i], arg);
                    }
                    else
                    {
                        ast.add_node(arg, ast_f32_constant{.value = i == 3 ? 1.f : 0.f});
                    }
                }

                outputs.emplace_back(out);
                return true;
            }
        };

        void register_node_checked(node_graph_registry& registry, node_descriptor desc)
        {
            registry.register_node(std::move(desc)).assert_value("Failed to register particle node");
        }

        void register_primitive_checked(node_graph_registry& registry, node_primitive_type desc)
        {
            registry.register_primitive_type(std::move(desc)).assert_value("Failed to register particle primitive");
        }

        template <typename T>
        void register_simple(node_graph_registry& registry)
        {
            register_node_checked(registry,
                {
                    .id = T::id,
                    .name = string{T::name},
                    .category = string{T::category},
                    .instantiate = [](const any&) -> unique_ptr<node_interface> { return allocate_unique<T>(); },
                });
        }

        void register_get_attr(
            node_graph_registry& registry, uuid nodeId, cstring_view name, hashed_string_view fieldName, uuid typeId)
        {
            struct ud
            {
                hashed_string_view fieldName;
                uuid typeId;
                uuid pinId;
                cstring_view name;
            };

            register_node_checked(registry,
                {
                    .id = nodeId,
                    .name = string{name},
                    .category = "Particles/Get",
                    .instantiate = [](const any& data) -> unique_ptr<node_interface>
                    {
                        const auto* u = data.as<ud>();
                        return allocate_unique<get_attribute_node>(u->fieldName, u->typeId, u->pinId, u->name);
                    },
                    .userdata = make_any<ud>(ud{fieldName, typeId, nodeId, name}),
                });
        }

        void register_set_attr(node_graph_registry& registry,
            uuid nodeId,
            cstring_view name,
            hashed_string_view fieldName,
            uuid typeId,
            node_primitive_kind kind)
        {
            struct ud
            {
                hashed_string_view fieldName;
                uuid typeId;
                node_primitive_kind kind;
                uuid pinId;
                cstring_view name;
            };

            register_node_checked(registry,
                {
                    .id = nodeId,
                    .name = string{name},
                    .category = "Particles/Set",
                    .instantiate = [](const any& data) -> unique_ptr<node_interface>
                    {
                        const auto* u = data.as<ud>();
                        return allocate_unique<set_attribute_node>(u->fieldName, u->typeId, u->kind, u->pinId, u->name);
                    },
                    .userdata = make_any<ud>(ud{fieldName, typeId, kind, nodeId, name}),
                });
        }
    }

    void register_particle_nodes(node_graph_registry& registry)
    {
        // Primitive types
        register_primitive_checked(registry, make_node_primitive_type<node_primitive_kind::execution>());
        register_primitive_checked(registry, make_node_primitive_type<node_primitive_kind::boolean>());
        register_primitive_checked(registry, make_node_primitive_type<node_primitive_kind::i32>());
        register_primitive_checked(registry, make_node_primitive_type<node_primitive_kind::u32>());
        register_primitive_checked(registry, make_node_primitive_type<node_primitive_kind::f32>());
        register_primitive_checked(registry, make_node_primitive_type<node_primitive_kind::vec2>());
        register_primitive_checked(registry, make_node_primitive_type<node_primitive_kind::vec3>());
        register_primitive_checked(registry, make_node_primitive_type<node_primitive_kind::vec4>());

        constexpr uuid f32Id = get_node_primitive_type_id<node_primitive_kind::f32>();
        constexpr uuid vec3Id = get_node_primitive_type_id<node_primitive_kind::vec3>();
        constexpr uuid vec4Id = get_node_primitive_type_id<node_primitive_kind::vec4>();

        // Common math & constant nodes
        register_simple<bool_constant_node>(registry);
        register_simple<i32_constant_node>(registry);
        register_simple<f32_constant_node>(registry);
        register_simple<vec3_constant_node>(registry);
        register_simple<add_operator>(registry);
        register_simple<mul_operator>(registry);
        register_simple<vec_nodes::make_vec3_node>(registry);

        // Event root nodes
        register_node_checked(registry,
            {
                .id = on_spawn_id,
                .name = "On Spawn",
                .category = "Particles/Events",
                .instantiate = [](const any&) -> unique_ptr<node_interface>
                { return allocate_unique<particle_event_node>(on_spawn_id, "Spawn"); },
            });

        register_node_checked(registry,
            {
                .id = on_update_id,
                .name = "On Update",
                .category = "Particles/Events",
                .instantiate = [](const any&) -> unique_ptr<node_interface>
                { return allocate_unique<particle_event_node>(on_update_id, "Update"); },
            });

        // Convenience setup node
        register_node_checked(registry,
            {
                .id = init_particle_id,
                .name = "Init Particle",
                .category = "Particles/Setup",
                .instantiate = [](const any&) -> unique_ptr<node_interface>
                { return allocate_unique<init_particle_node>(); },
            });

        // Attribute Get nodes
        register_get_attr(registry, get_position_id, "Get Position", "position"_hsv, vec3Id);
        register_get_attr(registry, get_velocity_id, "Get Velocity", "velocity"_hsv, vec3Id);
        register_get_attr(registry, get_age_id, "Get Age", "age"_hsv, f32Id);
        register_get_attr(registry, get_lifetime_id, "Get Lifetime", "lifetime"_hsv, f32Id);
        register_get_attr(registry, get_size_id, "Get Size", "size"_hsv, f32Id);
        register_get_attr(registry, get_color_id, "Get Color", "color"_hsv, vec4Id);
        register_get_attr(registry, get_rotation_id, "Get Rotation", "rotation"_hsv, f32Id);
        register_get_attr(registry, get_emissive_id, "Get Emissive", "emissive"_hsv, f32Id);

        register_node_checked(registry,
            {
                .id = get_normalized_age_id,
                .name = "Get Normalized Age",
                .category = "Particles/Get",
                .instantiate = [](const any&) -> unique_ptr<node_interface>
                { return allocate_unique<get_normalized_age_node>(); },
            });

        // Attribute Set nodes
        register_set_attr(registry, set_position_id, "Set Position", "position"_hsv, vec3Id, node_primitive_kind::vec3);
        register_set_attr(registry, set_velocity_id, "Set Velocity", "velocity"_hsv, vec3Id, node_primitive_kind::vec3);
        register_set_attr(registry, set_age_id, "Set Age", "age"_hsv, f32Id, node_primitive_kind::f32);
        register_set_attr(registry, set_lifetime_id, "Set Lifetime", "lifetime"_hsv, f32Id, node_primitive_kind::f32);
        register_set_attr(registry, set_size_id, "Set Size", "size"_hsv, f32Id, node_primitive_kind::f32);
        register_set_attr(registry, set_color_id, "Set Color", "color"_hsv, vec4Id, node_primitive_kind::vec4);
        register_set_attr(registry, set_rotation_id, "Set Rotation", "rotation"_hsv, f32Id, node_primitive_kind::f32);
        register_set_attr(registry, set_emissive_id, "Set Emissive", "emissive"_hsv, f32Id, node_primitive_kind::f32);

        // Forces / motion helpers
        register_node_checked(registry,
            {
                .id = add_gravity_id,
                .name = "Add Gravity",
                .category = "Particles/Forces",
                .instantiate = [](const any&) -> unique_ptr<node_interface>
                { return allocate_unique<add_gravity_node>(); },
            });

        register_node_checked(registry,
            {
                .id = apply_drag_id,
                .name = "Apply Drag",
                .category = "Particles/Forces",
                .instantiate = [](const any&) -> unique_ptr<node_interface>
                { return allocate_unique<apply_drag_node>(); },
            });

        register_node_checked(registry,
            {
                .id = integrate_velocity_id,
                .name = "Integrate Velocity",
                .category = "Particles/Forces",
                .instantiate = [](const any&) -> unique_ptr<node_interface>
                { return allocate_unique<integrate_velocity_node>(); },
            });

        // Lifecycle nodes
        register_node_checked(registry,
            {
                .id = kill_particle_id,
                .name = "Kill Particle",
                .category = "Particles/Lifecycle",
                .instantiate = [](const any&) -> unique_ptr<node_interface>
                { return allocate_unique<kill_particle_node>(); },
            });

        register_node_checked(registry,
            {
                .id = kill_if_id,
                .name = "Kill If",
                .category = "Particles/Lifecycle",
                .instantiate = [](const any&) -> unique_ptr<node_interface> { return allocate_unique<kill_if_node>(); },
            });

        // Built-in inputs
        register_node_checked(registry,
            {
                .id = delta_time_id,
                .name = "Delta Time",
                .category = "Particles/Input",
                .instantiate = [](const any&) -> unique_ptr<node_interface>
                {
                    return allocate_unique<param_input_node>("deltaTime"_hsv,
                        get_node_primitive_type_id<node_primitive_kind::f32>(),
                        delta_time_id,
                        "Delta Time");
                },
            });

        register_node_checked(registry,
            {
                .id = total_time_id,
                .name = "Total Time",
                .category = "Particles/Input",
                .instantiate = [](const any&) -> unique_ptr<node_interface>
                {
                    return allocate_unique<param_input_node>("totalTime"_hsv,
                        get_node_primitive_type_id<node_primitive_kind::f32>(),
                        total_time_id,
                        "Total Time");
                },
            });

        register_node_checked(registry,
            {
                .id = emitter_position_id,
                .name = "Emitter Position",
                .category = "Particles/Input",
                .instantiate = [](const any&) -> unique_ptr<node_interface>
                {
                    return allocate_unique<param_input_node>("emitterPosition"_hsv,
                        get_node_primitive_type_id<node_primitive_kind::vec3>(),
                        emitter_position_id,
                        "Emitter Position");
                },
            });

        register_node_checked(registry,
            {
                .id = random_float_id,
                .name = "Random Float",
                .category = "Particles/Input",
                .instantiate = [](const any&) -> unique_ptr<node_interface>
                { return allocate_unique<random_float_node>(); },
            });

        // Comparisons
        register_node_checked(registry,
            {
                .id = less_than_f32_id,
                .name = "Less Than",
                .category = "Math/Compare",
                .instantiate = [](const any&) -> unique_ptr<node_interface>
                { return allocate_unique<compare_f32_node>(ast_binary_operator_kind::lt); },
            });

        register_node_checked(registry,
            {
                .id = greater_than_f32_id,
                .name = "Greater Than",
                .category = "Math/Compare",
                .instantiate = [](const any&) -> unique_ptr<node_interface>
                { return allocate_unique<compare_f32_node>(ast_binary_operator_kind::gt); },
            });

        // Color / Vec4
        register_node_checked(registry,
            {
                .id = color_constant_id,
                .name = "Make Color",
                .category = "Particles/Color",
                .instantiate = [](const any&) -> unique_ptr<node_interface>
                { return allocate_unique<color_constant_node>(); },
            });

        register_node_checked(registry,
            {
                .id = make_vec4_id,
                .name = "Make vec4",
                .category = "Vector",
                .instantiate = [](const any&) -> unique_ptr<node_interface>
                { return allocate_unique<make_vec4_node>(); },
            });
    }
}
