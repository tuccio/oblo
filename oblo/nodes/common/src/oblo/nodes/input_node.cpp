#include <oblo/nodes/common/input_node.hpp>

#include <oblo/ast/abstract_syntax_tree.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/nodes/node_descriptor.hpp>
#include <oblo/nodes/node_graph.hpp>
#include <oblo/properties/property_value_wrapper.hpp>
#include <oblo/properties/serialization/data_document.hpp>

namespace oblo
{
    namespace
    {
        constexpr uuid kInputOutPinId = "9f1d0b2a-4c3e-4b5a-8e6f-1a2b3c4d5e6f"_uuid;

        void sync_output_pin(const node_graph_context& g, const uuid& inputId)
        {
            if (inputId.is_nil())
            {
                return;
            }

            const graph_input_desc* const input = g.find_input(inputId);
            if (!input)
            {
                return;
            }

            buffered_array<h32<node_graph_out_pin>, 4> outPins;
            g.fetch_out_pins(outPins);

            if (!outPins.empty())
            {
                g.set_deduced_type(outPins[0], g.find_primitive_type_id(input->kind));
            }
        }
    }

    void input_node::on_create(const node_graph_context& g)
    {
        g.add_out_pin({
            .id = kInputOutPinId,
            .name = "Value",
        });

        sync_output_pin(g, m_inputId);
    }

    void input_node::on_input_change(const node_graph_context& g)
    {
        sync_output_pin(g, m_inputId);
    }

    void input_node::on_load(const node_graph_context& g)
    {
        sync_output_pin(g, m_inputId);
    }

    void input_node::fetch_properties_descriptors(dynamic_array<node_property_descriptor>&) const {}

    void input_node::store(data_document& doc, u32 nodeIndex) const
    {
        doc.child_value(nodeIndex, "id"_hsv, property_value_wrapper{m_inputId});
    }

    void input_node::load(const data_document& doc, u32 nodeIndex)
    {
        const u32 child = doc.find_child(nodeIndex, "id"_hsv);
        m_inputId = doc.read_uuid(child).value_or(uuid{});
    }

    void input_node::set_input_id(const uuid& inputId)
    {
        m_inputId = inputId;
    }

    const uuid& input_node::get_input_id() const
    {
        return m_inputId;
    }

    bool input_node::generate(const node_graph_context& g,
        abstract_syntax_tree& ast,
        h32<ast_node> parent,
        const span<const h32<ast_node>>,
        dynamic_array<h32<ast_node>>& outputs) const
    {
        if (m_inputId.is_nil())
        {
            return false;
        }

        const graph_input_desc* const input = g.find_input(m_inputId);
        if (!input)
        {
            return false;
        }

        string_builder nameBuf;
        node_graph::format_input_var_name(m_inputId, nameBuf);

        outputs.emplace_back(ast.add_node(parent, ast_variable_reference{.name = nameBuf.as<hashed_string_view>()}));
        return true;
    }
}