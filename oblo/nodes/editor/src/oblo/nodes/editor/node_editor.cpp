#define IMGUI_DEFINE_MATH_OPERATORS

#include <oblo/core/array_size.hpp>
#include <oblo/core/deque.hpp>
#include <oblo/core/handle_flat_pool_set.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/core/string/utf.hpp>
#include <oblo/core/type_id.hpp>
#include <oblo/core/unreachable.hpp>
#include <oblo/core/uuid.hpp>
#include <oblo/editor/ui/oblo_ui_host.hpp>
#include <oblo/editor/ui/property_table.hpp>
#include <oblo/math/vec2.hpp>
#include <oblo/math/vec2i.hpp>
#include <oblo/math/vec3.hpp>
#include <oblo/nodes/editor/node_editor.hpp>
#include <oblo/nodes/editor/node_graph_canvas.hpp>
#include <oblo/renderer/graph/frame_graph.hpp>
#include <oblo/nodes/node_descriptor.hpp>
#include <oblo/nodes/node_graph.hpp>
#include <oblo/nodes/node_graph_registry.hpp>
#include <oblo/nodes/node_primitive_type.hpp>
#include <oblo/nodes/node_property_descriptor.hpp>
#include <oblo/properties/property_value_wrapper.hpp>
#include <oblo/properties/serialization/data_document.hpp>

#include <imgui.h>
#include <imgui_internal.h>

#include <IconsFontAwesome6.h>

#include <algorithm>
#include <cmath>

namespace oblo
{
    namespace
    {
        constexpr f32 g_MinZoom{.25f};
        constexpr f32 g_MaxZoom{1.f};
        constexpr f32 g_ZoomSpeed{.05f};
        constexpr f32 g_DefaultRowHeight{28.f};

        constexpr f32 g_NodeRounding{6.f};
        constexpr f32 g_PinHoverThickness{2.f};
        constexpr f32 g_EdgeThickness{2.f};

        constexpr f32 g_TitleBarHeight{24.f};
        constexpr ImVec2 g_TitleTextMargin{8.f, 6.f};

        constexpr f32 g_NodeBackgroundAlpha{.9f};
        constexpr u32 g_EdgeColor{IM_COL32(255, 255, 255, 255)};
        constexpr u32 g_PinHoverColor{g_EdgeColor};

        constexpr ImU32 g_CategoriesColorPalette[] = {
            IM_COL32(230, 25, 75, 255),
            IM_COL32(60, 180, 75, 255),
            IM_COL32(255, 225, 25, 255),
            IM_COL32(67, 99, 216, 255),
            IM_COL32(245, 130, 49, 255),
            IM_COL32(145, 30, 180, 255),
            IM_COL32(100, 220, 170, 255),
            IM_COL32(190, 140, 255, 255),
        };

        constexpr u32 g_TypesColorPalette[] = {
            IM_COL32(230, 70, 70, 255),  // Soft Red
            IM_COL32(70, 180, 230, 255), // Sky Blue
            IM_COL32(250, 190, 60, 255), // Amber
            IM_COL32(90, 220, 120, 255), // Light Green
            IM_COL32(180, 90, 210, 255), // Lavender
            IM_COL32(255, 130, 60, 255), // Coral
            IM_COL32(70, 200, 190, 255), // Teal
            IM_COL32(160, 100, 60, 255), // Copper Brown
            IM_COL32(60, 120, 230, 255), // Blue
            IM_COL32(190, 80, 150, 255), // Rose
        };

        constexpr const char* g_AddNodePopup = "AddNodePopup";

        enum class draw_list_channel : u8
        {
            edges,
            nodes,
            enum_max,
        };

        enum class graph_element : u8
        {
            nil,
            node,
            in_pin,
            out_pin,
        };

        struct node_ui_data
        {
            u64 zOrder;

            u32 categoryIdx{};

            ImVec2 screenPosition;
            ImVec2 screenSize;
            ImVec2 logicalSize;
        };

        struct node_type_info
        {
            uuid id;
            string name;
            u32 categoryIdx;
        };

        struct node_category_info
        {
            cstring_view fullName;
            buffered_array<hashed_string_view, 4> directory;
        };

        f32 calculate_pin_y_offset(f32 y, f32 pinRowHeight, f32 zoom)
        {
            return (y + .5f * pinRowHeight) * zoom;
        }

        struct cubic_bezier
        {
            ImVec2 cp[4];
        };

        bool is_visible(const ImRect& clipRect, const ImRect& rect)
        {
            return clipRect.Overlaps(rect);
        }

        bool is_visible(const ImRect& clipRect, const cubic_bezier& curve)
        {
            const f32 minX = min(curve.cp[0].x, curve.cp[1].x, curve.cp[2].x, curve.cp[3].x);
            const f32 minY = min(curve.cp[0].y, curve.cp[1].y, curve.cp[2].y, curve.cp[3].y);

            const f32 maxX = max(curve.cp[0].x, curve.cp[1].x, curve.cp[2].x, curve.cp[3].x);
            const f32 maxY = max(curve.cp[0].y, curve.cp[1].y, curve.cp[2].y, curve.cp[3].y);

            return clipRect.Overlaps({minX, minY, maxX, maxY});
        }

        template <typename T>
        bool handle_property(
            oblo::data_document& propertiesDoc, const u32 propertyChild, hashed_string_view propertyName, T& value)
        {
            const bool modified =
                editor::ui::property_table::add(ImGui::GetID(propertyName.begin(), propertyName.end()),
                    propertyName,
                    value);

            if (modified)
            {
                const property_value_wrapper w{value};

                if (propertyChild == data_node::Invalid)
                {
                    propertiesDoc.child_value(propertiesDoc.get_root(), propertyName, w);
                }
                else
                {
                    propertiesDoc.make_value(propertyChild, w);
                }
            }

            return modified;
        }

        template <>
        bool handle_property<vec3>(
            oblo::data_document& propertiesDoc, const u32 propertyChild, hashed_string_view propertyName, vec3& value)
        {
            const bool modified =
                editor::ui::property_table::add(ImGui::GetID(propertyName.begin(), propertyName.end()),
                    propertyName,
                    value);

            if (modified)
            {
                if (propertyChild == data_node::Invalid)
                {
                    propertiesDoc.child_array(propertiesDoc.get_root(), propertyName);
                }
                else
                {
                    propertiesDoc.make_array(propertyChild);
                }

                for (u32 i = 0; i < 3; ++i)
                {
                    const u32 v = propertiesDoc.array_push_back(propertyChild);
                    const property_value_wrapper w{value[i]};
                    propertiesDoc.make_value(v, w);
                }
            }

            return modified;
        }

        [[nodiscard]] bool add_property(
            const hashed_string_view propertyName, node_primitive_kind kind, oblo::data_document& propertiesDoc)
        {
            bool modified = false;

            const u32 propertyChild = propertiesDoc.find_child(propertiesDoc.get_root(), propertyName);

            switch (kind)
            {
            case node_primitive_kind::f32: {
                f32 value = propertiesDoc.read_f32(propertyChild).value_or(0.f);
                modified |= handle_property(propertiesDoc, propertyChild, propertyName, value);
            }
            break;

            case node_primitive_kind::i32: {
                const f64 valuef64 = propertiesDoc.read_f64(propertyChild).value_or(0.);
                i32 value = narrow_cast<i32>(valuef64);
                modified |= handle_property(propertiesDoc, propertyChild, propertyName, value);
            }
            break;

            case node_primitive_kind::boolean: {
                bool value = propertiesDoc.read_bool(propertyChild).value_or(false);
                modified |= handle_property(propertiesDoc, propertyChild, propertyName, value);
            }
            break;

            case node_primitive_kind::vec3: {
                vec3 value{};

                if (propertiesDoc.is_array(propertyChild) && propertiesDoc.children_count(propertyChild) == 3)
                {
                    u32 i = 0;

                    for (const auto e : propertiesDoc.children(propertyChild))
                    {
                        value[i++] = propertiesDoc.read_f32(e).value_or(0.f);
                    }
                }

                modified |= handle_property(propertiesDoc, propertyChild, propertyName, value);
            }
            break;

            default:
                unreachable();
            }

            return modified;
        }

        u32 get_type_color(const uuid& type)
        {
            const usize index = hash<uuid>{}(type) % array_size(g_TypesColorPalette);
            return g_TypesColorPalette[index];
        }

        u32 get_category_color(const node_category_info& category)
        {
            const usize hash = category.directory.empty() ? 0 : category.directory.front().hash();
            const usize index = hash % array_size(g_CategoriesColorPalette);

            return g_CategoriesColorPalette[index];
        }
    }

    struct node_editor::impl
    {
        void update()
        {
            if (frameGraph && uiHost.begin_frame(ImGui::GetIO().DeltaTime))
            {
                const ImVec2 avail = ImGui::GetContentRegionAvail();
                canvas.update(uiHost.ui(), {0.f, 0.f, max(avail.x, 1.f), max(avail.y, 1.f)});
                uiHost.end_frame(*frameGraph);
                return;
            }

            const ImGuiID dockspaceId = ImGui::GetID("oblo_node_editor_dock");
            ImGui::DockSpace(dockspaceId);

            if (ImGui::Begin("Nodes"))
            {
                draw_workspace();
            }

            ImGui::End();
        }

        void draw_workspace()
        {
            auto& io = ImGui::GetIO();

            const u32 nodeBackgroundColor = ImGui::GetColorU32(ImGuiCol_TableRowBgAlt, g_NodeBackgroundAlpha);
            const u32 textColor = ImGui::GetColorU32(ImGuiCol_Text);
            const u32 nodeBorderColor = ImGui::GetColorU32(ImGuiCol_Border);
            const u32 selectedNodeBorderColor = ImGui::GetColorU32(ImGuiCol_Text);
            const u32 gridColor = ImGui::GetColorU32(ImGuiCol_Border);

            const auto [contentRegionX, contentRegionY] = ImGui::GetContentRegionAvail();
            const ImVec2 canvasSize{max(1.f, contentRegionX), max(1.f, contentRegionY)};

            ImGui::SetNextItemAllowOverlap();
            ImGui::InvisibleButton("canvas",
                canvasSize,
                ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);

            const bool isCanvasHovered = ImGui::IsItemHovered();
            const bool isCanvasActive = ImGui::IsItemActive();
            const bool isCanvasFocused = ImGui::IsItemFocused();

            const ImVec2 canvasPos = ImGui::GetItemRectMin();
            ImDrawList* const drawList = ImGui::GetWindowDrawList();

            drawListSplitter.Clear();
            drawListSplitter.Split(drawList, i32(draw_list_channel::enum_max));

            // Handle panning
            const bool isPanning = isCanvasActive && ImGui::IsMouseDragging(ImGuiMouseButton_Right);

            if (isPanning)
            {
                panOffset += io.MouseDelta;
            }
            else if (!disableRightClickContextMenuNextFrame)
            {
                ImGui::OpenPopupOnItemClick(g_AddNodePopup, ImGuiPopupFlags_MouseButtonRight);
            }

            disableRightClickContextMenuNextFrame = isPanning;

            // Handle zoom
            if (isCanvasHovered)
            {
                const f32 wheel = io.MouseWheel;

                if (wheel != 0.0f)
                {
                    const ImVec2 mouseInCanvas = io.MousePos - canvasPos - panOffset;
                    const f32 prevZoom = zoom;
                    zoom = ImClamp(zoom + wheel * g_ZoomSpeed, g_MinZoom, g_MaxZoom);
                    panOffset -= mouseInCanvas * (zoom - prevZoom);
                }
            }

            const ImVec2 origin = canvasPos + panOffset;

            const ImRect canvasAabb{canvasPos, canvasPos + canvasSize};

            // Draw grid
            const f32 gridStep = 64.f * zoom;

            for (f32 x = std::fmodf(panOffset.x, gridStep); x < canvasSize.x; x += gridStep)
            {
                drawList->AddLine(ImVec2(canvasPos.x + x, canvasPos.y),
                    ImVec2(canvasPos.x + x, canvasPos.y + canvasSize.y),
                    gridColor);
            }

            for (f32 y = std::fmodf(panOffset.y, gridStep); y < canvasSize.y; y += gridStep)
            {
                drawList->AddLine(ImVec2(canvasPos.x, canvasPos.y + y),
                    ImVec2(canvasPos.x + canvasSize.x, canvasPos.y + y),
                    gridColor);
            }

            // Settings for the looks and positioning of pins
            constexpr f32 pinInvisibleButtonPadding = 1.0f;
            constexpr f32 pinRadius = 5.0f;
            constexpr f32 pinTextMargin = 4.0f;
            constexpr f32 pinRowMargin = 4.0f;

            const f32 rounding = g_NodeRounding * zoom;
            const f32 titleBarScreenHeight = g_TitleBarHeight * zoom;

            const f32 firstY = (g_TitleBarHeight + pinRowMargin);
            const f32 pinRowHeight = ImGui::GetFontSize() + pinRowMargin;

            // We may want to have fonts available with different sizes, so it doesn't look as bad as it does when
            // zooming in/out
            ImFont* const font = ImGui::GetFont();
            const f32 fontSize = ImGui::GetFontSize() * zoom;

            dynamic_array<h32<node_graph_node>> nodes;
            graph->fetch_nodes(nodes);

            // Should maybe increase it to avoid running GC too often
            constexpr u32 gcThreshold = 0;

            const bool shouldGC = nodes.size() > gcThreshold + nodeUiData.size();

            h32_flat_extpool_dense_set<node_graph_node> gcSet;

            if (shouldGC)
            {
                gcSet.reserve_dense(nodeUiData.size());
                gcSet.reserve_sparse(nodeUiData.size());

                for (const h32 node : nodeUiData.keys())
                {
                    gcSet.emplace(node);
                }
            }

            const node_graph_registry& nodeGraphRegistry = graph->get_registry();

            dynamic_array<node_property_descriptor> propertyDescriptors;
            propertyDescriptors.reserve(32);
            data_document propertiesDoc;

            dynamic_array<h32<node_graph_in_pin>> inputPins;
            dynamic_array<h32<node_graph_out_pin>> outputPins;

            // Add all new nodes to the nodeUiData map, calculate new screenPositions
            for (const h32 node : nodes)
            {
                const auto [it, inserted] = nodeUiData.emplace(node);

                if (inserted)
                {
                    it->zOrder = increment_z_order();

                    // We keep the width fixed and estimate the height
                    it->logicalSize.x = 250;

                    inputPins.clear();
                    outputPins.clear();

                    const uuid nodeType = graph->get_type(node);

                    if (const auto typeIt = nodeTypeToDense.find(nodeType); typeIt != nodeTypeToDense.end())
                    {
                        const auto& nodeTypeInfo = nodeTypesInfo[typeIt->second];
                        it->categoryIdx = nodeTypeInfo.categoryIdx;
                    }

                    graph->fetch_in_pins(node, inputPins);
                    graph->fetch_out_pins(node, outputPins);

                    const u32 maxNumPins = max(inputPins.size32(), outputPins.size32());

                    propertyDescriptors.clear();
                    graph->fetch_properties_descriptors(node, propertyDescriptors);

                    const u32 numProperties = propertyDescriptors.size32();

                    // The row height is problematic because ImGui doesn't allow scaling items, so we add extra padding
                    constexpr f32 rowPadding = 5.f;

                    it->logicalSize.y = (g_TitleBarHeight + pinRowHeight * (1 + maxNumPins) +
                        (rowPadding + g_DefaultRowHeight) * numProperties);
                }
                else if (shouldGC)
                {
                    gcSet.erase(node);
                }

                const auto [posX, posY] = graph->get_ui_position(node);
                const ImVec2 pos{posX, posY};

                it->screenPosition = logical_to_screen(pos, origin);
                it->screenSize = it->logicalSize * zoom;
            }

            if (shouldGC)
            {
                for (const h32 removedNode : gcSet.keys())
                {
                    nodeUiData.erase(removedNode);
                }
            }

            bool clickedOnAnyNode = false;
            graph_element mouseHoveringElement = graph_element::nil;

            ImVec2 hoveredPinScreenPos;

            // Sort by Z order before drawing
            std::sort(nodes.begin(),
                nodes.end(),
                [this](const h32<node_graph_node> lhs, const h32<node_graph_node> rhs)
                { return nodeUiData.at(lhs).zOrder < nodeUiData.at(rhs).zOrder; });

            // Draw nodes
            drawListSplitter.SetCurrentChannel(drawList, i32(draw_list_channel::nodes));

            string_builder stringBuilder;

            for (const h32 node : nodes)
            {
                const auto& uiData = nodeUiData.at(node);

                const ImVec2 nodeScreenPos = uiData.screenPosition;
                const ImVec2 nodeScreenSize = uiData.screenSize;
                const ImVec2 nodeRectMin = nodeScreenPos;
                const ImVec2 nodeRectMax = nodeScreenPos + nodeScreenSize;

                // Used for clipping, we might still want to draw edges even when clipping nodes
                const ImVec2 nodeClipPadding{16.f, 16.f};
                const ImRect nodeClipRect{nodeRectMin - nodeClipPadding, nodeRectMax + nodeClipPadding};

                const bool isNodeVisible = is_visible(canvasAabb, nodeClipRect);

                if (isNodeVisible)
                {
                    ImGui::SetCursorScreenPos(nodeScreenPos);

                    // Draw node body
                    drawList->AddRectFilled(nodeScreenPos + ImVec2(0, titleBarScreenHeight),
                        nodeRectMax,
                        nodeBackgroundColor,
                        rounding,
                        ImDrawFlags_RoundCornersBottom);

                    // Draw title bar
                    drawList->AddRectFilled(nodeRectMin,
                        nodeScreenPos + ImVec2(nodeScreenSize.x, titleBarScreenHeight),
                        get_category_color(denseCategories[uiData.categoryIdx]),
                        rounding,
                        ImDrawFlags_RoundCornersTop);

                    // Highlight selected nodes with a white border
                    drawList->AddRect(nodeRectMin,
                        nodeRectMax,
                        selectedNode == node ? selectedNodeBorderColor : nodeBorderColor,
                        rounding);

                    cstring_view titleBarContent;

                    const uuid& nodeType = graph->get_type(node);

                    if (auto* const desc = graph->get_registry().find_node(nodeType))
                    {
                        titleBarContent = desc->name;
                    }
                    else
                    {
                        titleBarContent = "Unknown node";
                    }

                    // ImGui does not have an outline feature, so we render a shadow to improve visibility
                    constexpr ImVec2 textShadowOffset{1.5f, 1.5f};
                    constexpr u32 shadowColor = IM_COL32(0, 0, 0, 255);

                    drawList->AddText(font,
                        fontSize,
                        nodeScreenPos + (textShadowOffset + g_TitleTextMargin) * zoom,
                        shadowColor,
                        titleBarContent.c_str());

                    drawList->AddText(font,
                        fontSize,
                        nodeScreenPos + g_TitleTextMargin * zoom,
                        textColor,
                        titleBarContent.c_str());
                }

                bool inputConsumed = false;

                const f32 pinInvisibleButtonSize = max(1.f, (pinInvisibleButtonPadding + pinRadius * 2) * zoom);
                const ImVec2 pinInvisibleButtonSize2d{pinInvisibleButtonSize, pinInvisibleButtonSize};

                // Draw input pins, when the node is not visible we might still want to draw edges, if those are not
                // clipped (e.g. the source is visible)

                inputPins.clear();
                graph->fetch_in_pins(node, inputPins);

                for (u32 i = 0; i < inputPins.size32(); ++i)
                {
                    const h32 pin = inputPins[i];

                    if (isNodeVisible)
                    {
                        drawListSplitter.SetCurrentChannel(drawList, i32(draw_list_channel::nodes));

                        const f32 y = firstY + pinRowHeight * i;
                        const ImVec2 pinScreenPos =
                            nodeScreenPos + ImVec2{0.f, calculate_pin_y_offset(y, pinRowHeight, zoom)};

                        const uuid pinType = graph->get_deduced_type(pin);
                        const u32 inputColor = get_type_color(pinType);

                        drawList->AddCircleFilled(pinScreenPos, pinRadius * zoom, inputColor);

                        // Use an invisible button for input pin
                        ImGui::SetCursorScreenPos(pinScreenPos - ImVec2(pinRadius * zoom, pinRadius * zoom));

                        const bool isPinPressed =
                            ImGui::InvisibleButton(stringBuilder.format("##ipin{}", pin.value).c_str(),
                                ImVec2(pinRadius * 2 * zoom, pinRadius * 2 * zoom),
                                ImGuiButtonFlags_PressedOnClick);

                        const bool isPinHovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);

                        if (isPinHovered)
                        {
                            // Draw pin highlight when hovered
                            drawList->AddCircle(pinScreenPos,
                                pinRadius * zoom,
                                g_PinHoverColor,
                                0,
                                g_PinHoverThickness);

                            draw_pin_tooltip(nodeGraphRegistry, pinType);
                        }

                        // Handle dragging inputs
                        if (isPinPressed)
                        {
                            dragOffset = screen_to_logical(pinScreenPos, origin);
                            set_drag_source(pin);
                            inputConsumed = true;

                            // Clear input on click regardless
                            graph->clear_connected_output(pin);
                        }
                        else if (isPinHovered)
                        {
                            if (ImGui::IsMouseReleased(ImGuiMouseButton_Left))
                            {
                                // If we were dragging an edge, connect it
                                if (dragSource == graph_element::out_pin)
                                {
                                    graph->clear_connected_output(pin);
                                    graph->connect(draggedOutPin, pin);
                                }

                                reset_drag_source();
                            }

                            mouseHoveringElement = graph_element::in_pin;
                            hoveredPinScreenPos = pinScreenPos;
                        }

                        const cstring_view name = graph->get_name(pin);

                        drawList->AddText(font,
                            fontSize,
                            pinScreenPos + ImVec2((pinRadius + pinTextMargin) * zoom, -fontSize * .5f),
                            textColor,
                            name.c_str());
                    }

                    if (const auto srcPin = graph->get_connected_output(pin))
                    {
                        const auto srcNode = graph->get_owner_node(srcPin);

                        const auto& srcNodeUiData = nodeUiData.at(srcNode);
                        const auto& dstNodeUiData = nodeUiData.at(node);

                        const ImVec2 srcNodeScreenPos = srcNodeUiData.screenPosition;
                        const ImVec2 dstNodeScreenPos = dstNodeUiData.screenPosition;

                        const f32 dstY = firstY + pinRowHeight * i;

                        const ImVec2 dstPinScreenPos =
                            dstNodeScreenPos + ImVec2{0.f, calculate_pin_y_offset(dstY, pinRowHeight, zoom)};

                        // Find the pin index at the source to calculate
                        outputPins.clear();
                        graph->fetch_out_pins(srcNode, outputPins);

                        u32 srcIndex = 0;

                        for (u32 j = 0; j < outputPins.size32(); ++j)
                        {
                            if (outputPins[j] == srcPin)
                            {
                                srcIndex = j;
                                break;
                            }
                        }

                        const f32 srcY = firstY + pinRowHeight * srcIndex;

                        const ImVec2 srcPinScreenPos = srcNodeScreenPos +
                            ImVec2{srcNodeUiData.screenSize.x, calculate_pin_y_offset(srcY, pinRowHeight, zoom)};

                        // TODO: Clipping of the edge
                        const auto curve = calculate_edge_control_points(srcPinScreenPos, dstPinScreenPos);

                        if (is_visible(canvasAabb, curve))
                        {
                            drawListSplitter.SetCurrentChannel(drawList, i32(draw_list_channel::edges));
                            draw_edge(*drawList, curve, g_EdgeColor);
                        }
                    }
                }

                if (isNodeVisible)
                {
                    // Draw output pins, only if the node is visible
                    outputPins.clear();
                    graph->fetch_out_pins(node, outputPins);

                    drawListSplitter.SetCurrentChannel(drawList, i32(draw_list_channel::nodes));

                    for (u32 i = 0; i < outputPins.size32(); ++i)
                    {
                        const h32 pin = outputPins[i];

                        const f32 y = firstY + pinRowHeight * i;
                        const ImVec2 pinScreenPos =
                            nodeScreenPos + ImVec2{nodeScreenSize.x, calculate_pin_y_offset(y, pinRowHeight, zoom)};

                        const uuid pinType = graph->get_deduced_type(pin);
                        const u32 outputColor = get_type_color(pinType);

                        drawList->AddCircleFilled(pinScreenPos, pinRadius * zoom, outputColor);

                        // Use an invisible button for output pin
                        ImGui::SetCursorScreenPos(pinScreenPos - ImVec2(pinRadius * zoom, pinRadius * zoom));
                        const bool isPinPressed =
                            ImGui::InvisibleButton(stringBuilder.format("##opin{}", pin.value).c_str(),
                                ImVec2(pinRadius * 2 * zoom, pinRadius * 2 * zoom),
                                ImGuiButtonFlags_PressedOnClick);

                        const bool isPinHovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);

                        if (isPinHovered)
                        {
                            // Draw pin highlight when hovered
                            drawList->AddCircle(pinScreenPos,
                                pinRadius * zoom,
                                g_PinHoverColor,
                                0,
                                g_PinHoverThickness);

                            draw_pin_tooltip(nodeGraphRegistry, pinType);
                        }

                        const cstring_view name = graph->get_name(pin);
                        const ImVec2 textSize = ImGui::CalcTextSize(name.c_str()) * zoom;

                        drawList->AddText(font,
                            fontSize,
                            pinScreenPos - ImVec2(textSize.x + pinRadius + pinTextMargin * zoom, fontSize * .5f),
                            textColor,
                            name.c_str());

                        // Handle dragging outputs
                        if (isPinPressed)
                        {
                            dragOffset = screen_to_logical(pinScreenPos, origin);
                            set_drag_source(pin);
                            inputConsumed = true;
                        }
                        else if (isPinHovered)
                        {
                            if (ImGui::IsMouseReleased(ImGuiMouseButton_Left))
                            {
                                // If we were dragging an edge, connect it
                                if (dragSource == graph_element::in_pin)
                                {
                                    graph->clear_connected_output(draggedInPin);
                                    graph->connect(pin, draggedInPin);
                                }

                                reset_drag_source();
                            }

                            mouseHoveringElement = graph_element::out_pin;
                            hoveredPinScreenPos = pinScreenPos;
                        }
                    }

                    // Draw the properties inside the node
                    propertyDescriptors.clear();

                    graph->fetch_properties_descriptors(node, propertyDescriptors);

                    if (!propertyDescriptors.empty())
                    {
                        propertiesDoc.init();
                        graph->store(node, propertiesDoc, propertiesDoc.get_root());

                        ImGui::PushStyleVar(ImGuiStyleVar_TabBorderSize, 0);
                        ImGui::PushStyleColor(ImGuiCol_TableBorderStrong, 0);
                        ImGui::PushStyleColor(ImGuiCol_TableBorderLight, 0);
                        ImGui::PushStyleColor(ImGuiCol_TableRowBg, 0);
                        ImGui::PushStyleColor(ImGuiCol_TableRowBgAlt, 0);

                        ImGui::SetCursorScreenPos({nodeScreenPos.x + pinTextMargin, ImGui::GetCursorScreenPos().y});

                        // Since we want to reuse items from property_table, we change the style to scale down
                        // everything according to the current zoom
                        const auto styleCopy = GImGui->Style;
                        GImGui->Style.ScaleAllSizes(zoom);
                        ImGui::SetWindowFontScale(zoom);

                        if (editor::ui::property_table::begin({nodeScreenSize.x - 2.f * pinTextMargin, 0.f},
                                g_DefaultRowHeight * zoom))
                        {
                            bool modified = false;

                            for (const node_property_descriptor& propertyDesc : propertyDescriptors)
                            {
                                auto* const primitiveType = nodeGraphRegistry.find_primitive_type(propertyDesc.typeId);

                                if (primitiveType)
                                {
                                    modified |= add_property(hashed_string_view{propertyDesc.name},
                                        primitiveType->kind,
                                        propertiesDoc);
                                }
                            }

                            if (modified)
                            {
                                graph->load(node, propertiesDoc, propertiesDoc.get_root());
                            }

                            editor::ui::property_table::end();
                        }

                        GImGui->Style = styleCopy;
                        ImGui::SetWindowFontScale(1.f);

                        ImGui::PopStyleColor(4);
                        ImGui::PopStyleVar();
                    }
                }

                if (!inputConsumed && ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
                    ImGui::IsMouseHoveringRect(nodeRectMin, nodeRectMax))
                {
                    // When pressing on the titlebar, start the node dragging
                    if (io.MousePos.y <= nodeScreenPos.y + titleBarScreenHeight)
                    {
                        set_drag_source(node);

                        // We store the offset to set the frame of reference over multiple frames
                        const vec2 uiPosition = graph->get_ui_position(node);
                        dragOffset = screen_to_logical(io.MousePos, origin) - ImVec2{uiPosition.x, uiPosition.y};
                    }

                    select_node(node);
                    clickedOnAnyNode = true;
                }
            }

            // Move node if dragging
            if (dragSource == graph_element::node && draggedNode && ImGui::IsMouseDragging(ImGuiMouseButton_Left))
            {
                const auto [newX, newY] = screen_to_logical(io.MousePos, origin) - dragOffset;
                graph->set_ui_position(draggedNode, {newX, newY});
            }
            else if (!clickedOnAnyNode && isCanvasHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            {
                reset_selection();
            }

            if (ImGui::IsMouseReleased(ImGuiMouseButton_Left))
            {
                reset_drag_source();
            }

            // While dragging, update the dragged edge that will be draw next frame
            if (dragSource == graph_element::out_pin || dragSource == graph_element::in_pin)
            {
                const ImVec2 dragSourceScreen = logical_to_screen(dragOffset, origin);

                ImVec2 curveEndPos = io.MousePos;

                if (mouseHoveringElement != graph_element::nil && dragSource != mouseHoveringElement)
                {
                    curveEndPos = hoveredPinScreenPos;
                }

                const auto curve = calculate_edge_control_points(dragSourceScreen, curveEndPos);

                if (is_visible(canvasAabb, curve))
                {
                    drawListSplitter.SetCurrentChannel(drawList, i32(draw_list_channel::edges));
                    draw_edge(*drawList, curve, g_EdgeColor);
                }
            }

            // We are done drawing nodes and edges
            drawListSplitter.Merge(drawList);

            // Handle node deletion
            if (isCanvasFocused && ImGui::IsKeyPressed(ImGuiKey_Delete, false))
            {
                if (selectedNode)
                {
                    graph->remove_node(selectedNode);

                    reset_selection();
                    reset_drag_source();
                }
            }

            if (isCanvasFocused && ImGui::IsKeyPressed(ImGuiKey_Space, false))
            {
                // When space is pressed, open the dialog at mouse position
                ImGui::OpenPopup(g_AddNodePopup);
                ImGui::SetNextWindowPos(io.MousePos, ImGuiCond_Appearing);
            }

            draw_add_node_dialog(origin);
        }

        cubic_bezier calculate_edge_control_points(const ImVec2& src, const ImVec2& dst) const;

        void draw_edge(ImDrawList& drawList, const cubic_bezier& curve, const oblo::u32 edgeColor) const;

        ImVec2 logical_to_screen(const ImVec2& logical, const ImVec2& origin) const noexcept
        {
            return origin + logical * zoom;
        }

        ImVec2 screen_to_logical(const ImVec2& logical, const ImVec2& origin) const noexcept
        {
            return (logical - origin) / zoom;
        }

        void reset_drag_source()
        {
            dragSource = graph_element::nil;
            draggedNode = {};
        }

        void set_drag_source(h32<node_graph_node> source)
        {
            OBLO_ASSERT(source);
            dragSource = graph_element::node;
            draggedNode = source;
        }

        void set_drag_source(h32<node_graph_in_pin> source)
        {
            OBLO_ASSERT(source);
            dragSource = graph_element::in_pin;
            draggedInPin = source;
        }

        void set_drag_source(h32<node_graph_out_pin> source)
        {
            OBLO_ASSERT(source);
            dragSource = graph_element::out_pin;
            draggedOutPin = source;
        }

        void select_node(h32<node_graph_node> node)
        {
            selectedNode = node;
            nodeUiData.at(node).zOrder = increment_z_order();
        }

        void reset_selection()
        {
            selectedNode = {};
        }

        u64 increment_z_order()
        {
            return ++nextZOrder;
        }

        void draw_add_node_dialog(const ImVec2& origin);

        void init_node_types();

        void draw_pin_tooltip(const node_graph_registry& reg, const uuid& pinType)
        {
            if (ImGui::BeginTooltip())
            {
                auto* const typeDesc = reg.find_primitive_type(pinType);

                if (typeDesc)
                {
                    ImGui::TextUnformatted(typeDesc->name.data(), typeDesc->name.data() + typeDesc->name.size());
                }

                ImGui::EndTooltip();
            }
        }

        u64 nextZOrder{};
        node_graph* graph{};
        frame_graph* frameGraph{};
        editor::oblo_ui_host uiHost;
        node_graph_canvas canvas;
        ImVec2 panOffset{0.f, 0.f};
        ImVec2 dragOffset{0.f, 0.f};
        f32 zoom{1.f};
        bool disableRightClickContextMenuNextFrame{false};

        graph_element dragSource{graph_element::nil};

        union {
            h32<node_graph_node> draggedNode;
            h32<node_graph_out_pin> draggedOutPin;
            h32<node_graph_in_pin> draggedInPin;
        };

        h32<node_graph_node> selectedNode{};

        h32_flat_extpool_dense_map<node_graph_node, node_ui_data> nodeUiData;

        ImDrawListSplitter drawListSplitter;
        ImGuiTextFilter addNodeFilter;
        ImVec2 addNodePosition;

        unordered_map<uuid, u32, hash<uuid>> nodeTypeToDense;
        std::unordered_map<string, u32, hash<string>> categoriesToDense;
        dynamic_array<node_category_info> denseCategories;
        dynamic_array<node_type_info> nodeTypesInfo;
    };

    node_editor::node_editor() = default;

    node_editor::node_editor(node_editor&&) noexcept = default;

    node_editor::~node_editor()
    {
        if (m_impl && m_impl->frameGraph)
        {
            m_impl->uiHost.shutdown(*m_impl->frameGraph);
        }
    }

    node_editor& node_editor::operator=(node_editor&&) noexcept = default;

    void node_editor::init(node_graph& g, frame_graph* fg)
    {
        m_impl = allocate_unique<impl>();
        m_impl->graph = &g;
        m_impl->frameGraph = fg;
        if (fg)
        {
            m_impl->uiHost.init(*fg);
            m_impl->canvas.init(g);
        }

        m_impl->init_node_types();
    }

    void node_editor::update()
    {
        m_impl->update();
    }

    cubic_bezier node_editor::impl::calculate_edge_control_points(const ImVec2& src, const ImVec2& dst) const
    {
        const f32 cpOffset = (src.x < dst.x ? 64.f : -64.f) * zoom;

        cubic_bezier curve;

        curve.cp[0] = src;
        curve.cp[1] = src + ImVec2(cpOffset, 0);
        curve.cp[2] = dst - ImVec2(cpOffset, 0);
        curve.cp[3] = dst;

        return curve;
    }

    void node_editor::impl::draw_edge(ImDrawList& drawList, const cubic_bezier& curve, const oblo::u32 edgeColor) const
    {
        drawList.AddBezierCubic(curve.cp[0], curve.cp[1], curve.cp[2], curve.cp[3], edgeColor, g_EdgeThickness);
    }

    void node_editor::impl::draw_add_node_dialog(const ImVec2& origin)
    {
        constexpr ImVec2 popupSize{480, 480};

        ImGui::SetNextWindowSize(popupSize, ImGuiCond_Appearing);

        if (ImGui::BeginPopup(g_AddNodePopup))
        {
            string_builder builder;

            const bool isAppearing = ImGui::IsWindowAppearing();

            if (isAppearing)
            {
                addNodeFilter.Clear();
                addNodePosition = ImGui::GetMousePos();
            }

            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);

            if (ImGui::InputTextWithHint("##search",
                    "Filter ... " ICON_FA_MAGNIFYING_GLASS,
                    addNodeFilter.InputBuf,
                    array_size(addNodeFilter.InputBuf)))
            {
                addNodeFilter.Build();
            }

            if (isAppearing)
            {
                // Set focus on filter when opening the popup
                ImGui::ActivateItemByID(ImGui::GetItemID());
            }

            ImGui::BeginChild("NodeListRegion", {}, true, ImGuiWindowFlags_AlwaysVerticalScrollbar);

            // The first category is a dummy we use to simplify the code that follows
            u32 lastCategoryIdx = 0;

            dynamic_array<bool> isExpanded;
            isExpanded.reserve(32);

            for (const auto& desc : nodeTypesInfo)
            {
                const node_category_info& thisCategory = denseCategories[desc.categoryIdx];
                const cstring_view thisCategoryStr = thisCategory.fullName;

                if (!addNodeFilter.PassFilter(desc.name.c_str()) && !addNodeFilter.PassFilter(thisCategoryStr.c_str()))
                {
                    continue;
                }

                if (lastCategoryIdx != desc.categoryIdx)
                {
                    const node_category_info& lastCategory = denseCategories[lastCategoryIdx];

                    const usize maxCommonDepth = min(thisCategory.directory.size(), lastCategory.directory.size());

                    usize commonDepth;

                    for (commonDepth = 0; commonDepth < maxCommonDepth; ++commonDepth)
                    {
                        if (lastCategory.directory[commonDepth] != thisCategory.directory[commonDepth])
                        {
                            break;
                        }
                    }

                    for (usize d = commonDepth; d < lastCategory.directory.size(); ++d)
                    {
                        if (!isExpanded[d])
                        {
                            break;
                        }

                        ImGui::TreePop();
                    }

                    isExpanded.resize(commonDepth);

                    bool currentlyExpanded =
                        std::all_of(isExpanded.begin(), isExpanded.end(), [](bool v) { return v; });

                    isExpanded.resize(thisCategory.directory.size());

                    for (usize d = commonDepth; d < thisCategory.directory.size(); ++d)
                    {
                        if (!currentlyExpanded)
                        {
                            isExpanded[d] = false;
                            continue;
                        }

                        builder.clear().append(thisCategory.directory[d]);
                        currentlyExpanded = ImGui::TreeNodeEx(builder.c_str(), ImGuiTreeNodeFlags_DefaultOpen);
                        isExpanded[d] = currentlyExpanded;
                    }
                }

                if (!isExpanded.empty() && isExpanded.back())
                {
                    if (ImGui::TreeNodeEx(desc.name.c_str(), ImGuiTreeNodeFlags_Leaf))
                    {
                        ImGui::TreePop();
                    }

                    if (ImGui::IsItemClicked())
                    {
                        // Add node at mouse position
                        const h32 newNode = graph->add_node(desc.id);

                        if (newNode)
                        {
                            const ImVec2 logicalPos = screen_to_logical(addNodePosition, origin);

                            graph->set_ui_position(newNode, {logicalPos.x, logicalPos.y});
                        }

                        ImGui::CloseCurrentPopup();
                    }
                }

                lastCategoryIdx = desc.categoryIdx;
            }

            // Finally pop all the nodes for the last category
            const node_category_info& lastCategory = denseCategories[lastCategoryIdx];
            for (usize d = 0; d < lastCategory.directory.size(); ++d)
            {
                if (isExpanded[d])
                {
                    ImGui::TreePop();
                }
            }

            ImGui::EndChild();

            ImGui::EndPopup();
        }
    }

    void node_editor::impl::init_node_types()
    {
        dynamic_array<const node_descriptor*> nodeTypes;

        const auto& reg = graph->get_registry();
        reg.fetch_nodes(nodeTypes);

        nodeTypesInfo.reserve(nodeTypes.size());

        // We keep one dummy empty category just to simplify the UI code
        denseCategories.clear();
        denseCategories.emplace_back();

        for (auto* const desc : nodeTypes)
        {
            const auto [it, inserted] = categoriesToDense.emplace(desc->category, denseCategories.size32());

            if (inserted)
            {
                // Our categories look something like this: path/to/category
                // We want to split them into tokens to simplify the UI updates later
                auto& newCategory = denseCategories.emplace_back();

                usize start = 0;
                const string_view category = desc->category;

                while (true)
                {
                    const usize sep = category.find_first_of('/', start);

                    if (sep > start)
                    {
                        const hashed_string_view subCategory{string_view{it->first}.substr(start, sep)};
                        newCategory.fullName = desc->category;
                        newCategory.directory.emplace_back(subCategory);
                    }

                    if (sep == string_view::npos)
                    {
                        break;
                    }

                    start = sep + 1;
                }
            }

            nodeTypesInfo.push_back({
                .id = desc->id,
                .name = desc->name,
                .categoryIdx = it->second,
            });
        }

        std::sort(nodeTypesInfo.begin(),
            nodeTypesInfo.end(),
            [this](const node_type_info& lhs, const node_type_info& rhs)
            {
                const string_view lhsCategoryName = denseCategories[lhs.categoryIdx].fullName;
                const string_view rhsCategoryName = denseCategories[rhs.categoryIdx].fullName;

                const i32 categoryOrder = utf8_compare(lhsCategoryName, rhsCategoryName);

                if (categoryOrder < 0)
                {
                    return true;
                }
                else if (categoryOrder > 0)
                {
                    return false;
                }

                return utf8_compare(lhs.name, rhs.name) < 0;
            });

        for (u32 i = 0; i < nodeTypesInfo.size32(); ++i)
        {
            [[maybe_unused]] const auto [_, typeInserted] = nodeTypeToDense.emplace(nodeTypesInfo[i].id, i);
            OBLO_ASSERT(typeInserted);
        }
    }
}