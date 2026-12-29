#include <oblo/nodes/editor/node_graph_canvas.hpp>

#include <oblo/core/array_size.hpp>
#include <oblo/core/buffered_array.hpp>
#include <oblo/core/dynamic_array.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/core/utility.hpp>
#include <oblo/core/uuid.hpp>
#include <oblo/nodes/node_descriptor.hpp>
#include <oblo/nodes/node_graph_registry.hpp>
#include <oblo/nodes/node_property_descriptor.hpp>
#include <oblo/properties/property_value_wrapper.hpp>
#include <oblo/properties/serialization/data_document.hpp>

#include <cmath>

namespace oblo
{
    namespace
    {
        constexpr f32 min_zoom = 0.25f;
        constexpr f32 max_zoom = 2.0f;
        constexpr f32 node_width = 180.f;
        constexpr f32 title_height = 24.f;
        constexpr f32 pin_row_height = 22.f;
        constexpr f32 prop_row_height = 28.f;
        constexpr f32 pin_radius = 5.f;
        constexpr f32 grid_step = 32.f;
        constexpr f32 palette_width = 440.f;
        constexpr f32 palette_height = 420.f;
        constexpr uuid kInputNodeId = "d7bb0a4d-6598-4fb7-b4a7-2e014a82979f"_uuid;
        constexpr hashed_string_view kGraphInputDragPayload = "oblo_graph_input_uuid"_hsv;

        h32<node_graph_node> spawn_graph_input_node(node_graph& graph, const uuid& varId, vec2 graphPos)
        {
            const auto newNode = graph.add_node(kInputNodeId);
            if (!newNode)
            {
                return {};
            }

            data_document tmpDoc;
            tmpDoc.init();
            tmpDoc.child_value(tmpDoc.get_root(), "id"_hsv, property_value_wrapper{varId});
            graph.load(newNode, tmpDoc, tmpDoc.get_root());
            graph.set_ui_position(newNode, graphPos);
            return newNode;
        }

        constexpr ui::color g_CategoryPalette[] = {
            {0.20f, 0.34f, 0.50f, 0.88f}, // Slate Blue
            {0.18f, 0.42f, 0.38f, 0.88f}, // Deep Teal
            {0.38f, 0.25f, 0.48f, 0.88f}, // Dusty Plum
            {0.48f, 0.32f, 0.18f, 0.88f}, // Warm Ochre
            {0.46f, 0.22f, 0.26f, 0.88f}, // Muted Crimson
            {0.24f, 0.40f, 0.28f, 0.88f}, // Forest Sage
        };

        constexpr ui::color g_CustomPinPalette[] = {
            {0.58f, 0.54f, 0.88f, 1.f}, // Periwinkle
            {0.44f, 0.68f, 0.92f, 1.f}, // Sky
            {0.84f, 0.54f, 0.72f, 1.f}, // Lilac Rose
            {0.88f, 0.64f, 0.44f, 1.f}, // Peach
        };

        f32 compute_node_height(const node_graph& graph, h32<node_graph_node> nodeId, u32 pinRows)
        {
            buffered_array<node_property_descriptor, 8> props;
            graph.fetch_properties_descriptors(nodeId, props);

            f32 propsH = 0.f;
            const auto& registry = graph.get_registry();
            const uuid vec4Id = registry.find_primitive_type_id(node_primitive_kind::vec4);

            for (const auto& p : props)
            {
                const u32 propRows = (p.typeId == vec4Id && p.hint == node_property_hint::color) ? 2u : 1u;
                propsH += f32(propRows) * prop_row_height;
            }

            if (!props.empty())
            {
                propsH += 8.f;
            }

            return title_height + max(pinRows, 1u) * pin_row_height + propsH + 8.f;
        }

        ui::color category_color(string_view category)
        {
            const usize h = hash<string_view>{}(category);
            return g_CategoryPalette[h % array_size(g_CategoryPalette)];
        }

        bool is_execution_pin(const node_graph_registry& registry, const uuid& typeId)
        {
            const auto* const pt = registry.find_primitive_type(typeId);
            return pt && pt->kind == node_primitive_kind::execution;
        }

        ui::color pin_type_color(const node_graph_registry& registry, const uuid& typeId)
        {
            if (const auto* const pt = registry.find_primitive_type(typeId))
            {
                switch (pt->kind)
                {
                case node_primitive_kind::execution:
                    return {0.94f, 0.95f, 0.98f, 1.f};
                case node_primitive_kind::boolean:
                    return {0.90f, 0.34f, 0.40f, 1.f};
                case node_primitive_kind::i32:
                    return {0.26f, 0.80f, 0.76f, 1.f};
                case node_primitive_kind::f32:
                    return {0.48f, 0.84f, 0.48f, 1.f};
                case node_primitive_kind::vec3:
                    return {0.94f, 0.74f, 0.32f, 1.f};
                default:
                    break;
                }
            }

            const usize h = hash<uuid>{}(typeId);
            return g_CustomPinPalette[h % array_size(g_CustomPinPalette)];
        }

        void draw_pin_shape(
            ui::context& ctx, vec2 center, f32 radius, ui::color col, bool isExecution, const ui::rect& clip)
        {
            if (isExecution)
            {
                ui::draw_command tri{};
                tri.kind = ui::draw_command_kind::triangle;
                tri.fill = col;
                tri.triangle = {
                    .p0 = {center.x - radius, center.y - radius * 1.15f},
                    .p1 = {center.x + radius * 1.25f, center.y},
                    .p2 = {center.x - radius, center.y + radius * 1.15f},
                };
                ctx.add_layer_draw_command(tri, ui::draw_layer::floating, &clip);
            }
            else
            {
                ui::draw_command dot{};
                dot.kind = ui::draw_command_kind::rect;
                dot.fill = col;
                dot.rect = {
                    .bounds = {center.x - radius, center.y - radius, radius * 2.f, radius * 2.f},
                    .cornerRadius = vec4::splat(radius),
                };
                ctx.add_layer_draw_command(dot, ui::draw_layer::floating, &clip);
            }
        }
        bool are_pin_types_compatible(const node_graph_registry& registry, const uuid& srcType, const uuid& dstType)
        {
            if (is_execution_pin(registry, srcType) || is_execution_pin(registry, dstType))
            {
                return srcType == dstType;
            }

            if (srcType == uuid{} || dstType == uuid{})
            {
                return true;
            }

            if (srcType == dstType)
            {
                return true;
            }

            return registry.find_promotion_rule(srcType, dstType) == dstType;
        }

        string_view resolve_node_title(
            const node_graph& graph, const node_graph_registry& registry, h32<node_graph_node> nodeId)
        {
            const uuid nodeType = graph.get_type(nodeId);
            if (nodeType == kInputNodeId)
            {
                data_document tmpDoc;
                tmpDoc.init();
                graph.store(nodeId, tmpDoc, tmpDoc.get_root());
                if (const u32 idNode = tmpDoc.find_child(tmpDoc.get_root(), "id"_hsv); idNode != data_node::Invalid)
                {
                    if (const auto varId = tmpDoc.read_uuid(idNode))
                    {
                        if (const graph_input_desc* const input = graph.find_input(*varId);
                            input && !input->name.empty())
                        {
                            return input->name.as<string_view>();
                        }
                    }
                }
            }

            const auto* const desc = registry.find_node(nodeType);
            return desc ? desc->name.as<string_view>() : string_view{"Node"};
        }

        f32 compute_node_width(
            const node_graph& graph, const node_graph_registry& registry, h32<node_graph_node> nodeId)
        {
            const string_view title = resolve_node_title(graph, registry, nodeId);
            const f32 titleW = f32(title.size()) * 8.2f + 24.f;
            return max(node_width, titleW);
        }

        void sort_node_descs(dynamic_array<const node_descriptor*>& descs)
        {
            for (usize i = 1; i < descs.size(); ++i)
            {
                const node_descriptor* const key = descs[i];
                const string_view keyCat = key ? key->category.as<string_view>() : string_view{};
                const string_view keyName = key ? key->name.as<string_view>() : string_view{};
                usize j = i;
                while (j > 0)
                {
                    const node_descriptor* const prev = descs[j - 1];
                    const string_view prevCat = prev ? prev->category.as<string_view>() : string_view{};
                    const string_view prevName = prev ? prev->name.as<string_view>() : string_view{};
                    const auto keyCatSv = keyCat.as<std::string_view>();
                    const auto prevCatSv = prevCat.as<std::string_view>();
                    const bool keyBeforePrev = (keyCatSv < prevCatSv) ||
                        (keyCatSv == prevCatSv && keyName.as<std::string_view>() < prevName.as<std::string_view>());
                    if (!keyBeforePrev)
                    {
                        break;
                    }
                    descs[j] = descs[j - 1];
                    --j;
                }
                descs[j] = key;
            }
        }

        void populate_compatible_nodes(const node_graph_registry& registry,
            const uuid& pinType,
            bool matchInputs,
            dynamic_array<const node_descriptor*>& outDescs)
        {
            outDescs.clear();

            dynamic_array<const node_descriptor*> allDescs;
            registry.fetch_nodes(allDescs);

            node_graph probe;
            probe.init(registry);

            dynamic_array<h32<node_graph_in_pin>> probeInPins;
            dynamic_array<h32<node_graph_out_pin>> probeOutPins;

            for (const node_descriptor* desc : allDescs)
            {
                if (!desc)
                {
                    continue;
                }

                const h32<node_graph_node> n = probe.add_node(desc->id);
                if (!n)
                {
                    continue;
                }

                bool compatible = false;

                if (matchInputs)
                {
                    probeInPins.clear();
                    probe.fetch_in_pins(n, probeInPins);
                    for (const auto p : probeInPins)
                    {
                        if (are_pin_types_compatible(registry, pinType, probe.get_deduced_type(p)))
                        {
                            compatible = true;
                            break;
                        }
                    }
                }
                else
                {
                    probeOutPins.clear();
                    probe.fetch_out_pins(n, probeOutPins);
                    for (const auto p : probeOutPins)
                    {
                        if (are_pin_types_compatible(registry, probe.get_deduced_type(p), pinType))
                        {
                            compatible = true;
                            break;
                        }
                    }
                }

                probe.remove_node(n);

                if (compatible)
                {
                    outDescs.push_back(desc);
                }
            }
        }
    }

    void node_graph_canvas::init(node_graph& graph)
    {
        m_graph = &graph;
        m_selectedNode = {};
        m_multiSelected.clear();
        m_draggingNode = {};
        m_marqueeActive = false;
        m_wiringFromOut = {};
        m_wiringFromIn = {};
        m_pendingWireOut = {};
        m_pendingWireIn = {};
    }

    namespace
    {
        h32<node_graph_node> resolve_node(const unordered_map<h32<node_graph_node>, h32<node_graph_node>>& remap,
            h32<node_graph_node> id)
        {
            h32<node_graph_node> cur = id;
            for (u32 i = 0; i < 32; ++i)
            {
                const auto it = remap.find(cur);
                if (it == remap.end() || it->second == cur)
                {
                    break;
                }
                cur = it->second;
            }
            return cur;
        }

        class move_nodes_command final : public editor::undo_command
        {
        public:
            struct entry
            {
                h32<node_graph_node> node;
                vec2 before;
                vec2 after;
            };

            move_nodes_command(node_graph& g,
                unordered_map<h32<node_graph_node>, h32<node_graph_node>>& remap,
                dynamic_array<entry> entries) : m_graph{g}, m_remap{remap}, m_entries{std::move(entries)}
            {
            }

            void execute() override
            {
                for (const auto& e : m_entries)
                {
                    m_graph.set_ui_position(resolve_node(m_remap, e.node), e.after);
                }
            }

            void undo() override
            {
                for (const auto& e : m_entries)
                {
                    m_graph.set_ui_position(resolve_node(m_remap, e.node), e.before);
                }
            }

            string_view description() const override
            {
                return m_entries.size() == 1 ? "Move Node" : "Move Nodes";
            }

        private:
            node_graph& m_graph;
            unordered_map<h32<node_graph_node>, h32<node_graph_node>>& m_remap;
            dynamic_array<entry> m_entries;
        };

        class connect_pins_command final : public editor::undo_command
        {
        public:
            connect_pins_command(node_graph& g,
                h32<node_graph_out_pin> prevOut,
                h32<node_graph_out_pin> newOut,
                h32<node_graph_in_pin> inPin) : m_graph{g}, m_prevOut{prevOut}, m_newOut{newOut}, m_inPin{inPin}
            {
            }

            void execute() override
            {
                if (m_newOut)
                {
                    m_graph.connect(m_newOut, m_inPin);
                }
                else
                {
                    m_graph.clear_connected_output(m_inPin);
                }
            }

            void undo() override
            {
                if (m_prevOut)
                {
                    m_graph.connect(m_prevOut, m_inPin);
                }
                else
                {
                    m_graph.clear_connected_output(m_inPin);
                }
            }

            string_view description() const override
            {
                return m_newOut ? "Connect Pins" : "Disconnect Pin";
            }

        private:
            node_graph& m_graph;
            h32<node_graph_out_pin> m_prevOut;
            h32<node_graph_out_pin> m_newOut;
            h32<node_graph_in_pin> m_inPin;
        };

        class add_node_command final : public editor::undo_command
        {
        public:
            add_node_command(node_graph& g,
                unordered_map<h32<node_graph_node>, h32<node_graph_node>>& remap,
                h32<node_graph_node> created,
                uuid typeId,
                vec2 pos) : m_graph{g}, m_remap{remap}, m_logicalNode{created}, m_typeId{typeId}, m_pos{pos}
            {
            }

            void execute() override {}

            void undo() override
            {
                const auto live = resolve_node(m_remap, m_logicalNode);
                if (live)
                {
                    m_pos = m_graph.get_ui_position(live);
                    m_graph.remove_node(live);
                }
            }

            void redo() override
            {
                const auto recreated = m_graph.add_node(m_typeId);
                if (recreated)
                {
                    m_graph.set_ui_position(recreated, m_pos);
                    m_remap.emplace(m_logicalNode, recreated);
                }
            }

            string_view description() const override
            {
                return "Add Node";
            }

        private:
            node_graph& m_graph;
            unordered_map<h32<node_graph_node>, h32<node_graph_node>>& m_remap;
            h32<node_graph_node> m_logicalNode;
            uuid m_typeId;
            vec2 m_pos;
        };

        class remove_nodes_command final : public editor::undo_command
        {
        public:
            struct saved_node
            {
                h32<node_graph_node> logicalId;
                uuid typeId;
                vec2 pos;
            };

            remove_nodes_command(node_graph& g,
                unordered_map<h32<node_graph_node>, h32<node_graph_node>>& remap,
                dynamic_array<h32<node_graph_node>> nodes) : m_graph{g}, m_remap{remap}
            {
                m_nodes.reserve(nodes.size());
                for (const auto n : nodes)
                {
                    const auto live = resolve_node(m_remap, n);
                    if (live)
                    {
                        m_nodes.push_back({
                            .logicalId = n,
                            .typeId = m_graph.get_type(live),
                            .pos = m_graph.get_ui_position(live),
                        });
                    }
                }
            }

            void execute() override
            {
                for (const auto& sn : m_nodes)
                {
                    const auto live = resolve_node(m_remap, sn.logicalId);
                    if (live)
                    {
                        m_graph.remove_node(live);
                    }
                }
            }

            void undo() override
            {
                for (const auto& sn : m_nodes)
                {
                    const auto recreated = m_graph.add_node(sn.typeId);
                    if (recreated)
                    {
                        m_graph.set_ui_position(recreated, sn.pos);
                        m_remap.emplace(sn.logicalId, recreated);
                    }
                }
            }

            string_view description() const override
            {
                return m_nodes.size() == 1 ? "Delete Node" : "Delete Nodes";
            }

        private:
            node_graph& m_graph;
            unordered_map<h32<node_graph_node>, h32<node_graph_node>>& m_remap;
            dynamic_array<saved_node> m_nodes;
        };
    }

    bool node_graph_canvas::update(ui::context& ctx, ui::rect bounds)
    {
        if (!m_graph || bounds.width <= 1.f || bounds.height <= 1.f)
        {
            return false;
        }

        bool modified = false;
        const ui::theme& t = ctx.get_theme();
        const vec2 mp = ctx.mouse_position();
        const ui::layout_id addPopupId = ctx.make_id("node_canvas_add_popup");
        const ui::layout_id dropTargetId = ctx.make_id("node_canvas_drop_target");
        const bool hoveredCanvas =
            bounds.contains(mp) && ctx.is_current_container_hovered() && !ctx.is_any_popup_open();

        // Invisible floating container covering the canvas so drag-and-drop from external panels (e.g. Variables)
        // works.
        if (ctx.is_dragging() && ctx.drag_drop_type() == kGraphInputDragPayload)
        {
            auto dropArea = ui::container_builder{}
                                .id(dropTargetId)
                                .floating({
                                    .offset = {bounds.x, bounds.y},
                                    .anchorToViewport = true,
                                })
                                .width(ui::fixed_size(bounds.width))
                                .height(ui::fixed_size(bounds.height))
                                .build(ctx.get_layout());

            if (ctx.begin_drag_drop_target(dropTargetId))
            {
                const auto payload = ctx.accept_drag_drop_payload(kGraphInputDragPayload);
                if (payload.size() == sizeof(uuid))
                {
                    uuid varId{};
                    std::memcpy(&varId, payload.data(), sizeof(uuid));
                    if (!varId.is_nil())
                    {
                        const vec2 dropPos = screen_to_graph(bounds, mp);
                        if (const auto newNode = spawn_graph_input_node(*m_graph, varId, dropPos))
                        {
                            m_selectedNode = newNode;
                            m_undoStack.push_executed(allocate_unique<add_node_command>(*m_graph,
                                m_nodeRemap,
                                newNode,
                                kInputNodeId,
                                dropPos));
                            modified = true;
                        }
                    }
                }
            }
        }

        // Background rect
        {
            ui::draw_command bg{};
            bg.kind = ui::draw_command_kind::rect;
            bg.fill = {0.07f, 0.08f, 0.10f, 1.f};
            bg.rect = {.bounds = bounds};
            ctx.add_draw_command(bg, &bounds);
        }

        // Background grid
        {
            const f32 step = grid_step * m_zoom;
            if (step >= 8.f)
            {
                const ui::color gridCol{0.14f, 0.15f, 0.19f, 1.f};
                const f32 startX = bounds.x + std::fmod(m_pan.x, step);
                const f32 startY = bounds.y + std::fmod(m_pan.y, step);

                for (f32 x = startX; x < bounds.x + bounds.width; x += step)
                {
                    ctx.draw_line({x, bounds.y}, {x, bounds.y + bounds.height}, gridCol, 1.f, &bounds);
                }
                for (f32 y = startY; y < bounds.y + bounds.height; y += step)
                {
                    ctx.draw_line({bounds.x, y}, {bounds.x + bounds.width, y}, gridCol, 1.f, &bounds);
                }
            }
        }

        // Zoom with mouse wheel
        if (hoveredCanvas && ctx.mouse_wheel().y != 0.f)
        {
            const vec2 before = screen_to_graph(bounds, mp);
            m_zoom = min(max(m_zoom + ctx.mouse_wheel().y * 0.1f, min_zoom), max_zoom);
            const vec2 after = screen_to_graph(bounds, mp);
            m_pan = m_pan + (after - before) * m_zoom;
        }

        // Pan with middle mouse button
        if (hoveredCanvas && ctx.mouse_clicked_this_frame(mouse_key::middle))
        {
            m_panning = true;
        }
        if (m_panning)
        {
            if (ctx.mouse_down_this_frame(mouse_key::middle))
            {
                m_pan = m_pan + ctx.mouse_delta();
            }
            else
            {
                m_panning = false;
            }
        }

        // Undo / Redo shortcuts when canvas is hovered
        if (hoveredCanvas && !ctx.want_capture_keyboard())
        {
            const bool ctrlDown = ctx.key_down(keyboard_key::left_ctrl) || ctx.key_down(keyboard_key::right_ctrl);
            const bool shiftDown = ctx.key_down(keyboard_key::left_shift) || ctx.key_down(keyboard_key::right_shift);
            if (ctrlDown && ctx.key_pressed_this_frame(keyboard_key::z))
            {
                if (shiftDown ? m_undoStack.redo() : m_undoStack.undo())
                {
                    clear_selection();
                    modified = true;
                }
            }
            else if (ctrlDown && ctx.key_pressed_this_frame(keyboard_key::y))
            {
                if (m_undoStack.redo())
                {
                    clear_selection();
                    modified = true;
                }
            }
        }

        // Delete selected node(s)
        if (hoveredCanvas && !ctx.want_capture_keyboard() && ctx.key_pressed_this_frame(keyboard_key::del))
        {
            if (!m_multiSelected.empty())
            {
                m_undoStack.push_and_execute(
                    allocate_unique<remove_nodes_command>(*m_graph, m_nodeRemap, m_multiSelected));
                m_multiSelected.clear();
                m_selectedNode = {};
                m_draggingNode = {};
                m_wiringFromOut = {};
                m_wiringFromIn = {};
                m_pendingWireOut = {};
                m_pendingWireIn = {};
                modified = true;
            }
            else if (m_selectedNode)
            {
                dynamic_array<h32<node_graph_node>> single;
                single.push_back(m_selectedNode);
                m_undoStack.push_and_execute(
                    allocate_unique<remove_nodes_command>(*m_graph, m_nodeRemap, std::move(single)));
                m_selectedNode = {};
                m_draggingNode = {};
                m_wiringFromOut = {};
                m_wiringFromIn = {};
                m_pendingWireOut = {};
                m_pendingWireIn = {};
                modified = true;
            }
        }

        auto& nodes = m_scratchNodes;
        nodes.clear();
        m_graph->fetch_nodes(nodes);

        // Press 'F' to frame all nodes
        if (hoveredCanvas && !ctx.want_capture_keyboard() && ctx.key_pressed_this_frame(keyboard_key::f) &&
            !nodes.empty())
        {
            vec2 mn{1e9f, 1e9f};
            vec2 mx{-1e9f, -1e9f};
            for (const auto n : nodes)
            {
                const vec2 p = m_graph->get_ui_position(n);
                mn.x = min(mn.x, p.x);
                mn.y = min(mn.y, p.y);
                mx.x = max(mx.x, p.x + node_width);
                mx.y = max(mx.y, p.y + 100.f);
            }
            const vec2 center = (mn + mx) * 0.5f;
            m_zoom = 1.f;
            m_pan = vec2{bounds.width * 0.5f, bounds.height * 0.5f} - center * m_zoom;
        }

        auto isNodeSelected = [&](h32<node_graph_node> n) -> bool
        {
            if (m_selectedNode == n)
            {
                return true;
            }
            for (const auto s : m_multiSelected)
            {
                if (s == n)
                {
                    return true;
                }
            }
            return false;
        };

        const node_graph_registry& registry = m_graph->get_registry();

        auto& inPinPos = m_scratchInPinPos;
        auto& outPinPos = m_scratchOutPinPos;
        inPinPos.clear();
        outPinPos.clear();

        h32<node_graph_in_pin> hoveredInPin{};
        h32<node_graph_out_pin> hoveredOutPin{};
        h32<node_graph_node> hoveredNode{};
        bool hoveredPropWidget = false;

        auto& inPins = m_scratchInPins;
        auto& outPins = m_scratchOutPins;
        inPins.clear();
        outPins.clear();

        const f32 pr = pin_radius * m_zoom;
        const f32 hitR2 = (pr + 4.f) * (pr + 4.f);

        // Pass 1: compute node bounds, pin positions, and hover targets
        for (const h32<node_graph_node> nodeId : nodes)
        {
            const vec2 gPos = m_graph->get_ui_position(nodeId);
            inPins.clear();
            outPins.clear();
            m_graph->fetch_in_pins(nodeId, inPins);
            m_graph->fetch_out_pins(nodeId, outPins);
            const u32 rows = max(u32(inPins.size()), u32(outPins.size()));

            const vec2 sPos = graph_to_screen(bounds, gPos);
            const f32 w = compute_node_width(*m_graph, registry, nodeId) * m_zoom;
            const f32 h = compute_node_height(*m_graph, nodeId, rows) * m_zoom;
            const ui::rect nodeRect{sPos.x, sPos.y, w, h};

            if (nodeRect.contains(mp))
            {
                hoveredNode = nodeId;
            }

            for (u32 i = 0; i < inPins.size(); ++i)
            {
                const h32<node_graph_in_pin> pin = inPins[i];
                const vec2 p{sPos.x, sPos.y + (title_height + (f32(i) + 0.5f) * pin_row_height + 4.f) * m_zoom};
                inPinPos[pin] = p;

                const vec2 d = mp - p;
                if ((d.x * d.x + d.y * d.y) <= hitR2)
                {
                    hoveredInPin = pin;
                }
            }

            for (u32 i = 0; i < outPins.size(); ++i)
            {
                const h32<node_graph_out_pin> pin = outPins[i];
                const vec2 p{sPos.x + w, sPos.y + (title_height + (f32(i) + 0.5f) * pin_row_height + 4.f) * m_zoom};
                outPinPos[pin] = p;

                const vec2 d = mp - p;
                if ((d.x * d.x + d.y * d.y) <= hitR2)
                {
                    hoveredOutPin = pin;
                }
            }
        }

        // Pass 2: draw existing wires behind nodes and pins
        for (const h32<node_graph_node> nodeId : nodes)
        {
            inPins.clear();
            m_graph->fetch_in_pins(nodeId, inPins);
            for (const h32<node_graph_in_pin> inPin : inPins)
            {
                const h32<node_graph_out_pin> outPin = m_graph->get_connected_output(inPin);
                if (!outPin)
                {
                    continue;
                }

                const auto itA = outPinPos.find(outPin);
                const auto itB = inPinPos.find(inPin);
                if (itA != outPinPos.end() && itB != inPinPos.end())
                {
                    const vec2 p0 = itA->second;
                    const vec2 p3 = itB->second;
                    const f32 dx = min(max(std::abs(p3.x - p0.x) * 0.45f, 36.f * m_zoom), 160.f * m_zoom);
                    const uuid outType = m_graph->get_deduced_type(outPin);
                    ui::color wireCol = pin_type_color(registry, outType);
                    wireCol.a = is_execution_pin(registry, outType) ? 0.92f : 0.78f;
                    const f32 wireThickness =
                        is_execution_pin(registry, outType) ? max(2.5f * m_zoom, 1.75f) : max(2.f * m_zoom, 1.5f);
                    ctx.draw_cubic_bezier(p0,
                        p0 + vec2{dx, 0.f},
                        p3 - vec2{dx, 0.f},
                        p3,
                        wireCol,
                        wireThickness,
                        &bounds);
                }
            }
        }

        // Pass 3: draw nodes and pins on top of wires, clipped strictly to the canvas bounds
        {
            auto nodesClip = ui::container_builder{}
                                 .id(ctx.make_id("node_canvas_clip"))
                                 .floating({
                                     .offset = {bounds.x, bounds.y},
                                     .anchorToViewport = true,
                                 })
                                 .width(ui::fixed_size(bounds.width))
                                 .height(ui::fixed_size(bounds.height))
                                 .clip_children(true)
                                 .build(ctx.get_layout());

            for (const h32<node_graph_node> nodeId : nodes)
            {
                const vec2 gPos = m_graph->get_ui_position(nodeId);
                inPins.clear();
                outPins.clear();
                m_graph->fetch_in_pins(nodeId, inPins);
                m_graph->fetch_out_pins(nodeId, outPins);
                const u32 rows = max(u32(inPins.size()), u32(outPins.size()));

                const vec2 sPos = graph_to_screen(bounds, gPos);
                const bool isSelected = isNodeSelected(nodeId);

                // Node card as a real UI container inside push_transform/pop_transform
                // so layout, clipping, hit-testing, and inline properties are all managed by oblo::ui.
                dynamic_array<node_property_descriptor> nodeProps;
                m_graph->fetch_properties_descriptors(nodeId, nodeProps);

                const f32 nodeWidthUnscaled = compute_node_width(*m_graph, registry, nodeId);

                data_document doc;
                bool propModified = false;
                if (!nodeProps.empty())
                {
                    doc.init();
                    m_graph->store(nodeId, doc, doc.get_root());
                }

                const uuid boolId = registry.find_primitive_type_id(node_primitive_kind::boolean);
                const uuid i32Id = registry.find_primitive_type_id(node_primitive_kind::i32);
                const uuid f32Id = registry.find_primitive_type_id(node_primitive_kind::f32);
                const uuid vec3Id = registry.find_primitive_type_id(node_primitive_kind::vec3);
                const uuid vec4Id = registry.find_primitive_type_id(node_primitive_kind::vec4);

                const auto* const desc = registry.find_node(m_graph->get_type(nodeId));
                const string_view title = resolve_node_title(*m_graph, registry, nodeId);
                const ui::color headerCol =
                    desc ? category_color(desc->category.as<string_view>()) : ui::color{0.20f, 0.24f, 0.34f, 0.90f};

                ctx.push_id(nodeId.value);
                const ui::layout_id nodeCardId = ctx.make_id("node_card");
                const ui::layout_id propsBoxId = ctx.make_id("node_props");
                ctx.push_transform(sPos, m_zoom);
                {
                    auto nodeCard = ui::container_builder{}
                                        .id(nodeCardId)
                                        .floating({
                                            .offset = {sPos.x - bounds.x, sPos.y - bounds.y},
                                            .anchorToViewport = false,
                                        })
                                        .width(ui::fixed_size(nodeWidthUnscaled))
                                        .direction(ui::layout_direction::top_to_bottom)
                                        .background_color({0.12f, 0.13f, 0.17f, 0.84f})
                                        .corner_radius(6.f)
                                        .border_color(isSelected ? t.accent : t.border)
                                        .border_width(isSelected ? 2.f : 1.f)
                                        .build(ctx.get_layout());

                    // Title bar
                    {
                        auto titleBar = ui::container_builder{}
                                            .width(ui::percent_size(1.f))
                                            .height(ui::fixed_size(title_height))
                                            .direction(ui::layout_direction::left_to_right)
                                            .align_y(ui::alignment_y::center)
                                            .padding({8.f, 8.f, 0.f, 0.f})
                                            .background_color(headerCol)
                                            .corner_radius({6.f, 6.f, 0.f, 0.f})
                                            .build(ctx.get_layout());
                        ui::label(ctx, {}, hashed_string_view{title});
                    }

                    // Pin rows
                    if (rows > 0)
                    {
                        auto pinsBox = ui::container_builder{}
                                           .width(ui::percent_size(1.f))
                                           .direction(ui::layout_direction::top_to_bottom)
                                           .padding({pin_radius + 6.f, pin_radius + 6.f, 4.f, 4.f})
                                           .build(ctx.get_layout());

                        for (u32 i = 0; i < rows; ++i)
                        {
                            auto pinRow = ui::container_builder{}
                                              .width(ui::percent_size(1.f))
                                              .height(ui::fixed_size(pin_row_height))
                                              .direction(ui::layout_direction::left_to_right)
                                              .align_y(ui::alignment_y::center)
                                              .build(ctx.get_layout());

                            if (i < inPins.size())
                            {
                                const cstring_view pinName = m_graph->get_name(inPins[i]);
                                if (!pinName.empty())
                                {
                                    ui::label(ctx,
                                        {},
                                        hashed_string_view{pinName.as<string_view>()},
                                        {.textColor = t.textDisabled});
                                }
                            }
                        }
                    }

                    // Inline editable properties rendered directly inside the node card container
                    if (!nodeProps.empty())
                    {
                        auto propsBox = ui::container_builder{}
                                            .id(propsBoxId)
                                            .width(ui::percent_size(1.f))
                                            .direction(ui::layout_direction::top_to_bottom)
                                            .padding({8.f, 8.f, 4.f, 8.f})
                                            .gap(4.f)
                                            .build(ctx.get_layout());

                        for (u32 pi = 0; pi < nodeProps.size(); ++pi)
                        {
                            const auto& prop = nodeProps[pi];
                            const hashed_string_view key{prop.name.as<string_view>()};
                            const u32 valNode = doc.find_child(doc.get_root(), key);

                            ctx.push_id(pi);

                            if (prop.typeId == vec4Id && prop.hint == node_property_hint::color)
                            {
                                f32 rgba[4]{1.f, 1.f, 1.f, 1.f};
                                if (valNode != data_node::Invalid && doc.is_array(valNode))
                                {
                                    u32 idx = 0;
                                    for (const u32 c : doc.children(valNode))
                                    {
                                        if (idx < 4)
                                        {
                                            rgba[idx++] = doc.read_f32(c).value_or(idx == 3 ? 1.f : 0.f);
                                        }
                                    }
                                }

                                // Row 1: color_edit3 (swatch + hex picker)
                                {
                                    auto rgbRow = ui::container_builder{}
                                                      .direction(ui::layout_direction::left_to_right)
                                                      .width(ui::percent_size(1.f))
                                                      .align_y(ui::alignment_y::center)
                                                      .build(ctx.get_layout());
                                    propModified |= ui::color_edit3(ctx, ctx.make_id("rgb"), rgba);
                                }

                                // Row 2: Alpha numeric input
                                {
                                    auto alphaRow = ui::container_builder{}
                                                        .direction(ui::layout_direction::left_to_right)
                                                        .width(ui::percent_size(1.f))
                                                        .gap(6.f)
                                                        .align_y(ui::alignment_y::center)
                                                        .build(ctx.get_layout());
                                    ui::label(ctx, {}, "A"_hsv);
                                    propModified |= ui::drag_float(ctx, ctx.make_id("alpha"), rgba[3], 0.01f, 0.f, 1.f);
                                }

                                if (propModified)
                                {
                                    const u32 arr = (valNode != data_node::Invalid && doc.is_array(valNode) &&
                                                        doc.children_count(valNode) == 4)
                                        ? valNode
                                        : doc.child_array(doc.get_root(), key, 4);
                                    u32 idx = 0;
                                    for (const u32 c : doc.children(arr))
                                    {
                                        if (idx < 4)
                                        {
                                            doc.make_value(c, property_value_wrapper{rgba[idx++]});
                                        }
                                    }
                                }
                            }
                            else if (prop.typeId == f32Id)
                            {
                                f32 v = valNode != data_node::Invalid ? doc.read_f32(valNode).value_or(0.f) : 0.f;
                                if (ui::drag_float(ctx, ctx.make_id("f"), v, 0.05f, 0.f, 0.f, ui::percent_size(1.f)))
                                {
                                    if (valNode != data_node::Invalid)
                                    {
                                        doc.make_value(valNode, property_value_wrapper{v});
                                    }
                                    else
                                    {
                                        doc.child_value(doc.get_root(), key, property_value_wrapper{v});
                                    }
                                    propModified = true;
                                }
                            }
                            else if (prop.typeId == i32Id)
                            {
                                i64 v =
                                    valNode != data_node::Invalid ? i64(i32(doc.read_u32(valNode).value_or(0u))) : 0;
                                if (ui::drag_int(ctx, ctx.make_id("i"), v, 1.f, 0, 0, ui::percent_size(1.f)))
                                {
                                    if (valNode != data_node::Invalid)
                                    {
                                        doc.make_value(valNode, property_value_wrapper{i32(v)});
                                    }
                                    else
                                    {
                                        doc.child_value(doc.get_root(), key, property_value_wrapper{i32(v)});
                                    }
                                    propModified = true;
                                }
                            }
                            else if (prop.typeId == boolId)
                            {
                                bool v = valNode != data_node::Invalid ? doc.read_bool(valNode).value_or(false) : false;
                                if (ui::checkbox(ctx, ctx.make_id("b"), v, key))
                                {
                                    if (valNode != data_node::Invalid)
                                    {
                                        doc.make_value(valNode, property_value_wrapper{v});
                                    }
                                    else
                                    {
                                        doc.child_value(doc.get_root(), key, property_value_wrapper{v});
                                    }
                                    propModified = true;
                                }
                            }
                            else if (prop.typeId == vec3Id)
                            {
                                f32 xyz[3]{0.f, 0.f, 0.f};
                                if (valNode != data_node::Invalid && doc.is_array(valNode))
                                {
                                    u32 idx = 0;
                                    for (const u32 c : doc.children(valNode))
                                    {
                                        if (idx < 3)
                                        {
                                            xyz[idx++] = doc.read_f32(c).value_or(0.f);
                                        }
                                    }
                                }

                                const ui::color axisColors[3]{
                                    {0.85f, 0.25f, 0.25f, 1.f},
                                    {0.25f, 0.80f, 0.30f, 1.f},
                                    {0.25f, 0.50f, 0.90f, 1.f},
                                };

                                auto row = ui::container_builder{}
                                               .direction(ui::layout_direction::left_to_right)
                                               .width(ui::percent_size(1.f))
                                               .gap(2.f)
                                               .build(ctx.get_layout());
                                for (u32 c = 0; c < 3; ++c)
                                {
                                    ctx.push_id(c);
                                    propModified |= ui::drag_float(ctx,
                                        ctx.make_id("v3"),
                                        xyz[c],
                                        0.05f,
                                        0.f,
                                        0.f,
                                        ui::percent_size(0.333f),
                                        axisColors[c]);
                                    ctx.pop_id();
                                }

                                if (propModified)
                                {
                                    const u32 arr = (valNode != data_node::Invalid && doc.is_array(valNode) &&
                                                        doc.children_count(valNode) == 3)
                                        ? valNode
                                        : doc.child_array(doc.get_root(), key, 3);
                                    u32 idx = 0;
                                    for (const u32 c : doc.children(arr))
                                    {
                                        if (idx < 3)
                                        {
                                            doc.make_value(c, property_value_wrapper{xyz[idx++]});
                                        }
                                    }
                                }
                            }
                            else if (prop.typeId == vec4Id)
                            {
                                f32 xyzw[4]{0.f, 0.f, 0.f, 0.f};
                                if (valNode != data_node::Invalid && doc.is_array(valNode))
                                {
                                    u32 idx = 0;
                                    for (const u32 c : doc.children(valNode))
                                    {
                                        if (idx < 4)
                                        {
                                            xyzw[idx++] = doc.read_f32(c).value_or(0.f);
                                        }
                                    }
                                }

                                const ui::color axisColors[4]{
                                    {0.85f, 0.25f, 0.25f, 1.f},
                                    {0.25f, 0.80f, 0.30f, 1.f},
                                    {0.25f, 0.50f, 0.90f, 1.f},
                                    {0.75f, 0.75f, 0.75f, 1.f},
                                };

                                auto row = ui::container_builder{}
                                               .direction(ui::layout_direction::left_to_right)
                                               .width(ui::percent_size(1.f))
                                               .gap(2.f)
                                               .build(ctx.get_layout());
                                for (u32 c = 0; c < 4; ++c)
                                {
                                    ctx.push_id(c);
                                    propModified |= ui::drag_float(ctx,
                                        ctx.make_id("v4"),
                                        xyzw[c],
                                        0.05f,
                                        0.f,
                                        0.f,
                                        ui::percent_size(0.25f),
                                        axisColors[c]);
                                    ctx.pop_id();
                                }

                                if (propModified)
                                {
                                    const u32 arr = (valNode != data_node::Invalid && doc.is_array(valNode) &&
                                                        doc.children_count(valNode) == 4)
                                        ? valNode
                                        : doc.child_array(doc.get_root(), key, 4);
                                    u32 idx = 0;
                                    for (const u32 c : doc.children(arr))
                                    {
                                        if (idx < 4)
                                        {
                                            doc.make_value(c, property_value_wrapper{xyzw[idx++]});
                                        }
                                    }
                                }
                            }

                            ctx.pop_id();
                        }
                    }
                }
                ctx.pop_transform();

                if (!nodeProps.empty() && (ctx.is_hovered_or_descendant(propsBoxId) || propModified))
                {
                    hoveredPropWidget = true;
                }

                ctx.pop_id();

                if (propModified)
                {
                    m_graph->load(nodeId, doc, doc.get_root());
                    modified = true;
                }

                // Input & output pin sockets drawn on top of the node card edges
                for (u32 i = 0; i < inPins.size(); ++i)
                {
                    const h32<node_graph_in_pin> pin = inPins[i];
                    const vec2 p = inPinPos[pin];
                    const bool hov = hoveredInPin == pin;
                    const uuid pinType = m_graph->get_deduced_type(pin);
                    const ui::color pCol = hov ? ui::color{1.f, 1.f, 1.f, 1.f} : pin_type_color(registry, pinType);
                    draw_pin_shape(ctx, p, pr, pCol, is_execution_pin(registry, pinType), bounds);
                }

                for (u32 i = 0; i < outPins.size(); ++i)
                {
                    const h32<node_graph_out_pin> pin = outPins[i];
                    const vec2 p = outPinPos[pin];
                    const bool hov = hoveredOutPin == pin;
                    const uuid pinType = m_graph->get_deduced_type(pin);
                    const ui::color pCol = hov ? ui::color{1.f, 1.f, 1.f, 1.f} : pin_type_color(registry, pinType);
                    draw_pin_shape(ctx, p, pr, pCol, is_execution_pin(registry, pinType), bounds);
                }
            }
        }

        // Right-click on an input pin disconnects its wire
        if (hoveredCanvas && hoveredInPin && ctx.mouse_clicked_this_frame(mouse_key::right))
        {
            const auto prevOut = m_graph->get_connected_output(hoveredInPin);
            if (prevOut)
            {
                m_undoStack.push_and_execute(
                    allocate_unique<connect_pins_command>(*m_graph, prevOut, h32<node_graph_out_pin>{}, hoveredInPin));
                modified = true;
            }
        }

        // Handle pin wiring, node dragging, and marquee box selection
        if (hoveredCanvas && !hoveredPropWidget && ctx.mouse_clicked_this_frame(mouse_key::left))
        {
            if (hoveredOutPin)
            {
                m_wiringFromOut = hoveredOutPin;
            }
            else if (hoveredInPin)
            {
                m_wiringFromIn = hoveredInPin;
            }
            else if (hoveredNode)
            {
                if (!isNodeSelected(hoveredNode))
                {
                    m_multiSelected.clear();
                    m_selectedNode = hoveredNode;
                }
                m_draggingNode = hoveredNode;
                m_dragLastGraphPos = screen_to_graph(bounds, mp);
                m_dragNodes.clear();
                m_dragStartPositions.clear();
                if (!m_multiSelected.empty())
                {
                    for (const auto n : m_multiSelected)
                    {
                        m_dragNodes.push_back(n);
                        m_dragStartPositions.push_back(m_graph->get_ui_position(n));
                    }
                }
                else
                {
                    m_dragNodes.push_back(m_draggingNode);
                    m_dragStartPositions.push_back(m_graph->get_ui_position(m_draggingNode));
                }
            }
            else
            {
                m_selectedNode = {};
                m_multiSelected.clear();
                m_marqueeActive = true;
                m_marqueeStart = mp;
            }
        }

        if (m_draggingNode)
        {
            if (ctx.mouse_down_this_frame(mouse_key::left))
            {
                const vec2 curGraphPos = screen_to_graph(bounds, mp);
                const vec2 delta = curGraphPos - m_dragLastGraphPos;
                m_dragLastGraphPos = curGraphPos;

                if (delta.x != 0.f || delta.y != 0.f)
                {
                    if (!m_multiSelected.empty())
                    {
                        for (const auto n : m_multiSelected)
                        {
                            m_graph->set_ui_position(n, m_graph->get_ui_position(n) + delta);
                        }
                    }
                    else
                    {
                        m_graph->set_ui_position(m_draggingNode, m_graph->get_ui_position(m_draggingNode) + delta);
                    }
                    modified = true;
                }
            }
            else
            {
                dynamic_array<move_nodes_command::entry> entries;
                for (usize i = 0; i < m_dragNodes.size(); ++i)
                {
                    const vec2 after = m_graph->get_ui_position(m_dragNodes[i]);
                    if (after.x != m_dragStartPositions[i].x || after.y != m_dragStartPositions[i].y)
                    {
                        entries.push_back({
                            .node = m_dragNodes[i],
                            .before = m_dragStartPositions[i],
                            .after = after,
                        });
                    }
                }
                if (!entries.empty())
                {
                    m_undoStack.push_executed(
                        allocate_unique<move_nodes_command>(*m_graph, m_nodeRemap, std::move(entries)));
                }
                m_dragNodes.clear();
                m_dragStartPositions.clear();
                m_draggingNode = {};
            }
        }

        if (m_marqueeActive)
        {
            const f32 x0 = min(m_marqueeStart.x, mp.x);
            const f32 y0 = min(m_marqueeStart.y, mp.y);
            const f32 x1 = max(m_marqueeStart.x, mp.x);
            const f32 y1 = max(m_marqueeStart.y, mp.y);
            const ui::rect marqueeRect{x0, y0, x1 - x0, y1 - y0};

            ui::draw_command mCmd{};
            mCmd.kind = ui::draw_command_kind::rect;
            mCmd.fill = {t.accent.r, t.accent.g, t.accent.b, 0.16f};
            mCmd.rect = {.bounds = marqueeRect, .borderColor = t.accent, .borderWidth = 1.f};
            ctx.add_draw_command(mCmd, &bounds);

            if (!ctx.mouse_down_this_frame(mouse_key::left))
            {
                m_marqueeActive = false;
                m_multiSelected.clear();
                for (const auto n : nodes)
                {
                    inPins.clear();
                    outPins.clear();
                    m_graph->fetch_in_pins(n, inPins);
                    m_graph->fetch_out_pins(n, outPins);
                    const u32 rows = max(u32(inPins.size()), u32(outPins.size()));
                    const vec2 sPos = graph_to_screen(bounds, m_graph->get_ui_position(n));
                    const f32 w = compute_node_width(*m_graph, registry, n) * m_zoom;
                    const f32 h = compute_node_height(*m_graph, n, rows) * m_zoom;
                    const ui::rect nr{sPos.x, sPos.y, w, h};
                    const bool overlaps = nr.x < marqueeRect.x + marqueeRect.width && nr.x + nr.width > marqueeRect.x &&
                        nr.y < marqueeRect.y + marqueeRect.height && nr.y + nr.height > marqueeRect.y;
                    if (overlaps)
                    {
                        m_multiSelected.push_back(n);
                    }
                }
                if (!m_multiSelected.empty())
                {
                    m_selectedNode = m_multiSelected.front();
                }
            }
        }

        if (m_wiringFromOut || m_wiringFromIn)
        {
            vec2 p0 = mp;
            if (m_wiringFromOut)
            {
                if (const auto it = outPinPos.find(m_wiringFromOut); it != outPinPos.end())
                {
                    p0 = it->second;
                }
            }
            else if (const auto it = inPinPos.find(m_wiringFromIn); it != inPinPos.end())
            {
                p0 = it->second;
            }

            const f32 dx = max(std::abs(mp.x - p0.x) * 0.5f, 40.f * m_zoom);
            ctx.draw_cubic_bezier(p0, p0 + vec2{dx, 0.f}, mp - vec2{dx, 0.f}, mp, t.accent, 2.f * m_zoom, &bounds);

            if (ctx.mouse_released_this_frame(mouse_key::left))
            {
                if (m_wiringFromOut && hoveredInPin)
                {
                    if (are_pin_types_compatible(registry,
                            m_graph->get_deduced_type(m_wiringFromOut),
                            m_graph->get_deduced_type(hoveredInPin)))
                    {
                        const auto prevOut = m_graph->get_connected_output(hoveredInPin);
                        m_undoStack.push_and_execute(
                            allocate_unique<connect_pins_command>(*m_graph, prevOut, m_wiringFromOut, hoveredInPin));
                        modified = true;
                    }
                }
                else if (m_wiringFromIn && hoveredOutPin)
                {
                    if (are_pin_types_compatible(registry,
                            m_graph->get_deduced_type(hoveredOutPin),
                            m_graph->get_deduced_type(m_wiringFromIn)))
                    {
                        const auto prevOut = m_graph->get_connected_output(m_wiringFromIn);
                        m_undoStack.push_and_execute(
                            allocate_unique<connect_pins_command>(*m_graph, prevOut, hoveredOutPin, m_wiringFromIn));
                        modified = true;
                    }
                }
                else if (hoveredCanvas && !hoveredInPin && !hoveredOutPin)
                {
                    m_pendingWireOut = m_wiringFromOut;
                    m_pendingWireIn = m_wiringFromIn;
                    m_addPopupPos = mp;
                    m_addPopupGraphPos = screen_to_graph(bounds, mp);
                    m_addSearchLen = 0;
                    m_addSearchBuf[0] = '\0';

                    const uuid draggedType = m_pendingWireOut ? m_graph->get_deduced_type(m_pendingWireOut)
                                                              : m_graph->get_deduced_type(m_pendingWireIn);
                    populate_compatible_nodes(registry, draggedType, bool(m_pendingWireOut), m_addNodeDescs);
                    sort_node_descs(m_addNodeDescs);

                    ctx.focus_text_input(ctx.make_id("add_search"));
                    ui::open_popup(ctx, addPopupId);
                }
                m_wiringFromOut = {};
                m_wiringFromIn = {};
            }
        }

        // Right-click "Add Node" searchable palette popup
        if (hoveredCanvas && !hoveredInPin && !hoveredOutPin && ctx.was_clicked_in_current_container(mouse_key::right))
        {
            m_pendingWireOut = {};
            m_pendingWireIn = {};
            m_addPopupPos = mp;
            m_addPopupGraphPos = screen_to_graph(bounds, mp);
            m_addSearchLen = 0;
            m_addSearchBuf[0] = '\0';
            m_addNodeDescs.clear();
            registry.fetch_nodes(m_addNodeDescs);
            sort_node_descs(m_addNodeDescs);
            ctx.focus_text_input(ctx.make_id("add_search"));
            ui::open_popup(ctx, addPopupId);
        }

        if (ui::begin_popup(ctx, addPopupId, m_addPopupPos))
        {
            ui::filter_input(ctx,
                ctx.make_id("add_search"),
                m_addSearchBuf,
                m_addSearchLen,
                u32(sizeof(m_addSearchBuf) - 1),
                "Search nodes..."_hsv,
                {.width = ui::fixed_size(palette_width)});

            {
                auto listScroll = ui::scroll_area(ctx,
                    ctx.make_id("add_list"),
                    {
                        .padding = {4.f, 14.f, 4.f, 4.f},
                        .gap = 1.f,
                        .width = ui::fixed_size(palette_width),
                        .height = ui::fixed_size(palette_height),
                    });

                const string_view filter{m_addSearchBuf, m_addSearchLen};
                const bool hasFilter = !filter.empty();

                constexpr u32 max_cat_depth = 8;
                hashed_string_view openPath[max_cat_depth]{};
                bool openState[max_cat_depth]{};
                u32 openDepth = 0;

                const auto popCategoriesTo = [&](u32 targetDepth)
                {
                    while (openDepth > targetDepth)
                    {
                        --openDepth;
                        if (openState[openDepth])
                        {
                            ui::tree_pop(ctx);
                            ctx.pop_id();
                        }
                    }
                };

                const ui::id_scope itemsScope{ctx, hasFilter ? "palette_filter" : "palette_browse"};
                u32 idx = 0;
                for (const node_descriptor* desc : m_addNodeDescs)
                {
                    if (!desc)
                    {
                        continue;
                    }
                    ++idx;
                    const string_view nameView = desc->name.as<string_view>();
                    const string_view catView = desc->category.as<string_view>();
                    if (hasFilter && !contains_icase(nameView, filter) && !contains_icase(catView, filter))
                    {
                        continue;
                    }

                    hashed_string_view curPath[max_cat_depth]{};
                    u32 curDepth = 0;
                    const string_view effectiveCat = catView.empty() ? string_view{"General"} : catView;

                    for (usize pos = 0; pos < effectiveCat.size() && curDepth < max_cat_depth;)
                    {
                        const usize slash = effectiveCat.find('/', pos);
                        const usize end = slash == string_view::npos ? effectiveCat.size() : slash;

                        if (end > pos)
                        {
                            curPath[curDepth++] = hashed_string_view{effectiveCat.substr(pos, end - pos)};
                        }

                        if (slash == string_view::npos)
                        {
                            break;
                        }

                        pos = slash + 1;
                    }

                    u32 commonDepth = 0;
                    while (commonDepth < openDepth && commonDepth < curDepth &&
                        openPath[commonDepth] == curPath[commonDepth])
                    {
                        ++commonDepth;
                    }

                    popCategoriesTo(commonDepth);

                    for (u32 d = commonDepth; d < curDepth; ++d)
                    {
                        const bool parentOpen = d == 0 || openState[d - 1];
                        openPath[d] = curPath[d];

                        if (!parentOpen)
                        {
                            openState[d] = false;
                            openDepth = d + 1;
                            continue;
                        }

                        const ui::layout_id catId = ctx.make_id(curPath[d]);
                        const bool opened = ui::tree_node(ctx, catId, curPath[d], {.defaultOpen = hasFilter});
                        openState[d] = opened;
                        openDepth = d + 1;

                        if (opened)
                        {
                            ctx.push_id(catId.value);
                        }
                    }

                    if (curDepth > 0 && !openState[curDepth - 1])
                    {
                        continue;
                    }

                    const ui::layout_id itemId = ctx.make_id(idx);
                    if (ui::selectable(ctx, itemId, hashed_string_view{desc->name.c_str()}))
                    {
                        const auto newNode = m_graph->add_node(desc->id);
                        if (newNode)
                        {
                            m_graph->set_ui_position(newNode, m_addPopupGraphPos);
                            m_selectedNode = newNode;

                            if (m_pendingWireOut)
                            {
                                const uuid srcType = m_graph->get_deduced_type(m_pendingWireOut);
                                inPins.clear();
                                m_graph->fetch_in_pins(newNode, inPins);
                                for (const auto p : inPins)
                                {
                                    if (are_pin_types_compatible(registry, srcType, m_graph->get_deduced_type(p)))
                                    {
                                        m_graph->connect(m_pendingWireOut, p);
                                        break;
                                    }
                                }
                            }
                            else if (m_pendingWireIn)
                            {
                                const uuid dstType = m_graph->get_deduced_type(m_pendingWireIn);
                                outPins.clear();
                                m_graph->fetch_out_pins(newNode, outPins);
                                for (const auto p : outPins)
                                {
                                    if (are_pin_types_compatible(registry, m_graph->get_deduced_type(p), dstType))
                                    {
                                        m_graph->connect(p, m_pendingWireIn);
                                        break;
                                    }
                                }
                            }

                            m_undoStack.push_executed(allocate_unique<add_node_command>(*m_graph,
                                m_nodeRemap,
                                newNode,
                                desc->id,
                                m_addPopupGraphPos));

                            modified = true;
                        }
                        m_pendingWireOut = {};
                        m_pendingWireIn = {};
                        ui::close_popup(ctx, addPopupId);
                        break;
                    }
                }
                popCategoriesTo(0);

                // Graph input variables (spawn an input_node getter referencing the chosen variable).
                const auto& graphInputs = m_graph->get_inputs();
                if (!graphInputs.empty() && registry.find_node(kInputNodeId))
                {
                    bool anyVarMatches = !hasFilter;
                    if (hasFilter)
                    {
                        for (const auto& var : graphInputs)
                        {
                            if (contains_icase(var.name.as<string_view>(), filter) ||
                                contains_icase("Variables", filter))
                            {
                                anyVarMatches = true;
                                break;
                            }
                        }
                    }

                    if (anyVarMatches)
                    {
                        const ui::layout_id varsCatId = ctx.make_id("palette_vars_cat");
                        if (ui::tree_node(ctx, varsCatId, "Variables"_hsv, {.defaultOpen = hasFilter}))
                        {
                            ctx.push_id(varsCatId.value);
                            for (u32 vi = 0; vi < u32(graphInputs.size()); ++vi)
                            {
                                const auto& var = graphInputs[vi];
                                const string_view varName = var.name.as<string_view>();
                                if (hasFilter && !contains_icase(varName, filter) &&
                                    !contains_icase("Variables", filter))
                                {
                                    continue;
                                }

                                if (ui::selectable(ctx, ctx.make_id(vi), hashed_string_view{varName}))
                                {
                                    if (const auto newNode =
                                            spawn_graph_input_node(*m_graph, var.id, m_addPopupGraphPos))
                                    {
                                        m_selectedNode = newNode;

                                        if (m_pendingWireOut)
                                        {
                                            const uuid srcType = m_graph->get_deduced_type(m_pendingWireOut);
                                            inPins.clear();
                                            m_graph->fetch_in_pins(newNode, inPins);
                                            for (const auto p : inPins)
                                            {
                                                if (are_pin_types_compatible(registry,
                                                        srcType,
                                                        m_graph->get_deduced_type(p)))
                                                {
                                                    m_graph->connect(m_pendingWireOut, p);
                                                    break;
                                                }
                                            }
                                        }
                                        else if (m_pendingWireIn)
                                        {
                                            const uuid dstType = m_graph->get_deduced_type(m_pendingWireIn);
                                            outPins.clear();
                                            m_graph->fetch_out_pins(newNode, outPins);
                                            for (const auto p : outPins)
                                            {
                                                if (are_pin_types_compatible(registry,
                                                        m_graph->get_deduced_type(p),
                                                        dstType))
                                                {
                                                    m_graph->connect(p, m_pendingWireIn);
                                                    break;
                                                }
                                            }
                                        }

                                        m_undoStack.push_executed(allocate_unique<add_node_command>(*m_graph,
                                            m_nodeRemap,
                                            newNode,
                                            kInputNodeId,
                                            m_addPopupGraphPos));
                                        modified = true;
                                    }

                                    m_pendingWireOut = {};
                                    m_pendingWireIn = {};
                                    ui::close_popup(ctx, addPopupId);
                                    break;
                                }
                            }
                            ui::tree_pop(ctx);
                            ctx.pop_id();
                        }
                    }
                }
            }
            ui::end_popup(ctx);
        }

        return modified;
    }
}
