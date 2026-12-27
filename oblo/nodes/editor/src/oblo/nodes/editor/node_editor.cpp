#include <oblo/nodes/editor/node_editor.hpp>

#include <oblo/core/allocation_helpers.hpp>
#include <oblo/nodes/editor/node_graph_canvas.hpp>
#include <oblo/nodes/node_graph.hpp>

namespace oblo
{
    struct node_editor::impl
    {
        node_graph* graph{};
        node_graph_canvas canvas;
    };

    node_editor::node_editor() = default;
    node_editor::node_editor(node_editor&&) noexcept = default;
    node_editor::~node_editor() = default;
    node_editor& node_editor::operator=(node_editor&&) noexcept = default;

    void node_editor::init(node_graph& g)
    {
        m_impl = allocate_unique<impl>();
        m_impl->graph = &g;
        m_impl->canvas.init(g);
    }

    void node_editor::update(ui::context& ctx, ui::rect bounds)
    {
        if (m_impl)
        {
            m_impl->canvas.update(ctx, bounds);
        }
    }

    h32<node_graph_node> node_editor::selected_node() const noexcept
    {
        return m_impl ? m_impl->canvas.selected_node() : h32<node_graph_node>{};
    }
}
