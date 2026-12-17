#include <oblo/ui/renderer/ui_layout_graph.hpp>

#include <oblo/ui/renderer/ui_layout_render_node.hpp>

namespace oblo::ui_layout_view
{
    frame_graph_template create(const frame_graph_registry& registry)
    {
        frame_graph_template graph;

        graph.init(registry);

        const auto render = graph.add_node<ui_layout_render_node>();

        graph.make_input(render, &ui_layout_render_node::inResolution, InResolution);
        graph.make_input(render, &ui_layout_render_node::inDrawCommands, InDrawCommands);
        graph.make_input(render, &ui_layout_render_node::inTextures, InTextures);
        graph.make_input(render, &ui_layout_render_node::inTextureCommands, InTextureCommands);
        graph.make_input(render, &ui_layout_render_node::inAtlasCache, InAtlasCache);
        graph.make_input(render, &ui_layout_render_node::inExternalImages, InExternalImages);
        graph.make_output(render, &ui_layout_render_node::outImage, OutLayoutImage);

        return graph;
    }
}

namespace oblo::ui_external_image_push_view
{
    frame_graph_template create(const frame_graph_registry& registry)
    {
        frame_graph_template graph;

        graph.init(registry);

        const auto push = graph.add_node<ui_external_image_push_node>();

        graph.make_input(push, &ui_external_image_push_node::inSlot, InSlot);
        graph.make_input(push, &ui_external_image_push_node::inTexture, InTexture);
        graph.make_output(push, &ui_external_image_push_node::outImageSink, OutImageSink);

        return graph;
    }
}