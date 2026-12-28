#pragma once

#include <oblo/core/handle.hpp>
#include <oblo/core/unique_ptr.hpp>
#include <oblo/ui/ui.hpp>

namespace oblo
{
    class node_graph;
    struct node_graph_node;

    class node_editor
    {
    public:
        node_editor();
        node_editor(const node_editor&) = delete;
        node_editor(node_editor&&) noexcept;
        ~node_editor();

        node_editor& operator=(const node_editor&) = delete;
        node_editor& operator=(node_editor&&) noexcept;

        void init(node_graph& g);

        void update(ui::context& ctx, ui::rect bounds);

        h32<node_graph_node> selected_node() const noexcept;

    private:
        struct impl;
        unique_ptr<impl> m_impl;
    };
}
