#include <oblo/scene/editor/mesh_inspector.hpp>

#include <oblo/core/data_format.hpp>
#include <oblo/core/iterator/enum_range.hpp>
#include <oblo/core/service_registry.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/editor/service_context.hpp>
#include <oblo/editor/services/incremental_id_pool.hpp>
#include <oblo/editor/ui/artifact_picker.hpp>
#include <oblo/editor/ui/oblo_ui_host.hpp>
#include <oblo/editor/window_manager.hpp>
#include <oblo/editor/window_update_context.hpp>
#include <oblo/resource/resource_ptr.hpp>
#include <oblo/resource/resource_registry.hpp>
#include <oblo/scene/resources/mesh.hpp>
#include <oblo/scene/resources/pbr_properties.hpp>
#include <oblo/scene/resources/traits.hpp>

#include <imgui.h>

namespace oblo::editor
{
    namespace
    {
        void format_element(string_builder& builder, const std::byte* data, data_format format, u32 index)
        {
            switch (format)
            {
            case data_format::u8:
                builder.format("{}", reinterpret_cast<const u8*>(data)[index]);
                break;
            case data_format::u16:
                builder.format("{}", reinterpret_cast<const u16*>(data)[index]);
                break;
            case data_format::u32:
                builder.format("{}", reinterpret_cast<const u32*>(data)[index]);
                break;
            case data_format::f32:
                builder.format("{:.3f}", reinterpret_cast<const f32*>(data)[index]);
                break;
            case data_format::vec2: {
                const f32* v = reinterpret_cast<const f32*>(data) + index * 2;
                builder.format("{:.3f}, {:.3f}", v[0], v[1]);
            }
            break;
            case data_format::vec3: {
                const f32* v = reinterpret_cast<const f32*>(data) + index * 3;
                builder.format("{:.3f}, {:.3f}, {:.3f}", v[0], v[1], v[2]);
            }
            break;
            case data_format::vec4: {
                const f32* v = reinterpret_cast<const f32*>(data) + index * 4;
                builder.format("{:.3f}, {:.3f}, {:.3f}, {:.3f}", v[0], v[1], v[2], v[3]);
            }
            break;
            case data_format::vec4u16: {
                const u16* v = reinterpret_cast<const u16*>(data) + index * 4;
                builder.format("{}, {}, {}, {}", v[0], v[1], v[2], v[3]);
            }
            break;
            default:
                builder.append("Unhandled format");
                break;
            }
        }
    }

    class mesh_inspector_window final
    {
    public:
        mesh_inspector_window(const resource_registry& resourceRegistry, uuid resourceId);
        ~mesh_inspector_window();

        bool init(const window_update_context& ctx);
        bool update(const window_update_context& ctx);

    private:
        const resource_registry* m_resourceRegistry{};
        incremental_id_pool* m_idPool{};
        u32 m_id{};
        uuid m_resourceId{};
        resource_ptr<mesh> m_meshPtr{};
        std::unordered_map<hashed_string_view, material_property_descriptor, hash<hashed_string_view>> m_propertyEditor;
        unique_ptr<ui::artifact_picker> m_artifactPicker;
        oblo_ui_host m_uiHost;
        frame_graph* m_frameGraph{};
        flags<attribute_kind> m_enabledAttributesMask{};
    };

    mesh_inspector_window::mesh_inspector_window(const resource_registry& resourceRegistry, uuid resourceId) :
        m_resourceRegistry{&resourceRegistry}, m_resourceId{resourceId}
    {
    }

    mesh_inspector_window::~mesh_inspector_window()
    {
        if (m_frameGraph)
        {
            m_uiHost.shutdown(*m_frameGraph);
        }

        if (m_idPool)
        {
            m_idPool->release<mesh_inspector_window>(m_id);
        }
    }

    bool mesh_inspector_window::init(const window_update_context& ctx)
    {
        m_idPool = ctx.services.find<incremental_id_pool>();

        if (!m_idPool)
        {
            return false;
        }

        m_id = m_idPool->acquire<mesh_inspector_window>();

        const resource_ptr<mesh> meshPtr = m_resourceRegistry->get_resource(m_resourceId).as<mesh>();

        if (!meshPtr)
        {
            return false;
        }

        m_meshPtr = meshPtr;
        m_meshPtr.load_start_async();

        m_enabledAttributesMask = flags<attribute_kind>::all();

        m_frameGraph = ctx.services.find<frame_graph>();
        if (m_frameGraph)
        {
            m_uiHost.init(*m_frameGraph);
        }

        return true;
    }

    bool mesh_inspector_window::update(const window_update_context&)
    {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(2, 2));

        bool isOpen{true};

        string_builder builder;
        builder.format("Mesh Inspector##{}", m_id);

        if (ImGui::Begin(builder.c_str(), &isOpen))
        {
            if (m_frameGraph && m_uiHost.begin_frame(ImGui::GetIO().DeltaTime))
            {
                ui::context& uiCtx = m_uiHost.ui();
                const ui::theme& t = uiCtx.get_theme();

                {
                    auto root = ui::scroll_area(uiCtx,
                        uiCtx.make_id("mesh_insp_root"),
                        {
                            .backgroundColor = t.panelBg,
                            .borderWidth = 0.f,
                            .cornerRadius = 0.f,
                            .padding = {8.f, 16.f, 8.f, 8.f},
                            .gap = 6.f,
                            .width = ui::percent_size(1.f),
                            .height = ui::percent_size(1.f),
                        });

                    if (!m_meshPtr || m_meshPtr.is_invalidated())
                    {
                        ui::label(uiCtx,
                            {},
                            "The mesh was invalidated, please reload to load the new resource"_hsv,
                            {.textColor = t.accent});

                        if (ui::button(uiCtx, uiCtx.make_id("reload_btn"), "Reload"_hsv))
                        {
                            m_meshPtr = m_resourceRegistry->get_resource(m_resourceId).as<mesh>();
                            m_meshPtr.load_start_async();
                        }
                    }

                    if (m_meshPtr.is_successfully_loaded())
                    {
                        const mesh& mesh = *m_meshPtr;

                        if (ui::collapsing_header(uiCtx, uiCtx.make_id("topology_hdr"), "Topology"_hsv, true))
                        {
                            constexpr const attribute_kind kinds[] = {
                                attribute_kind::indices,
                                attribute_kind::microindices,
                            };

                            constexpr const char* labels[] = {"Indices", "Microindices"};

                            for (u32 i = 0; i < 2; ++i)
                            {
                                const auto kind = kinds[i];

                                if (!mesh.has_attribute(kind))
                                {
                                    continue;
                                }

                                uiCtx.push_id(i);

                                if (ui::tree_node(uiCtx,
                                        uiCtx.make_id("topo_node"),
                                        hashed_string_view{labels[i]}))
                                {
                                    const auto bytes = mesh.get_attribute(kind);
                                    const auto format = mesh.get_attribute_format(kind);
                                    const u32 count = mesh.get_elements_count(kind);

                                    const ui::layout_id tblScrollId = uiCtx.make_id("topo_scroll");
                                    {
                                        auto tblScroll = ui::scroll_area(uiCtx,
                                            tblScrollId,
                                            {
                                                .backgroundColor = t.windowBg,
                                                .borderColor = t.border,
                                                .borderWidth = 1.f,
                                                .padding = {4.f, 14.f, 4.f, 4.f},
                                                .gap = 0.f,
                                                .width = ui::percent_size(1.f),
                                                .height = ui::fixed_size(160.f),
                                            });

                                        constexpr f32 rowH = 20.f;
                                        const f32 scrollY = uiCtx.get_scroll_offset(tblScrollId).y;
                                        const u32 firstRow = u32(max(0.f, scrollY / rowH));
                                        const u32 visibleCount = 12u;
                                        const u32 lastRow = min(count, firstRow + visibleCount);

                                        if (firstRow > 0)
                                        {
                                            auto topPad = ui::container_builder{}
                                                              .width(ui::percent_size(1.f))
                                                              .height(ui::fixed_size(f32(firstRow) * rowH))
                                                              .build(uiCtx.get_layout());
                                        }

                                        if (ui::begin_table(uiCtx, uiCtx.make_id("topo_tbl"), 2))
                                        {
                                            ui::table_setup_column(uiCtx, 0, "Key"_hsv, 0.f, 60.f);
                                            ui::table_setup_column(uiCtx, 1, "Value"_hsv, 1.f);
                                            if (firstRow == 0)
                                            {
                                                ui::table_headers_row(uiCtx);
                                            }

                                            for (u32 row = firstRow; row < lastRow; ++row)
                                            {
                                                ui::table_next_row(uiCtx);
                                                ui::table_set_column_index(uiCtx, 0);
                                                builder.clear().format("[{}]", row);
                                                ui::label(uiCtx,
                                                    {},
                                                    builder.as<hashed_string_view>(),
                                                    {.textColor = t.textDisabled});

                                                ui::table_set_column_index(uiCtx, 1);
                                                builder.clear();
                                                format_element(builder, bytes.data(), format, row);
                                                ui::label(uiCtx, {}, builder.as<hashed_string_view>());
                                            }

                                            ui::end_table(uiCtx);
                                        }

                                        if (lastRow < count)
                                        {
                                            auto botPad = ui::container_builder{}
                                                              .width(ui::percent_size(1.f))
                                                              .height(ui::fixed_size(f32(count - lastRow) * rowH))
                                                              .build(uiCtx.get_layout());
                                        }
                                    }

                                    ui::tree_pop(uiCtx);
                                }

                                uiCtx.pop_id();
                            }
                        }

                        if (ui::collapsing_header(uiCtx, uiCtx.make_id("vtx_attr_hdr"), "Vertex Attributes"_hsv, true))
                        {
                            constexpr const char* labels[] = {
                                "Indices",
                                "Microindices",
                                "Position",
                                "Normal",
                                "Tangent",
                                "Bitangent",
                                "UV0",
                                "Joint Indices",
                                "Joint Weights",
                            };

                            u32 activeColumns = 1;

                            {
                                auto colBar = ui::container_builder{}
                                                  .direction(ui::layout_direction::left_to_right)
                                                  .width(ui::percent_size(1.f))
                                                  .height(ui::fit_size())
                                                  .gap(8.f)
                                                  .align_y(ui::alignment_y::center)
                                                  .build(uiCtx.get_layout());

                                ui::label(uiCtx, {}, "Columns:"_hsv, {.textColor = t.textDisabled});

                                for (const attribute_kind kind : enum_range<attribute_kind>{})
                                {
                                    if (is_vertex_attribute(kind) && mesh.has_attribute(kind))
                                    {
                                        bool isEnabled = m_enabledAttributesMask.contains(kind);
                                        if (ui::checkbox(uiCtx,
                                                uiCtx.make_id(u32(kind) + 100u),
                                                isEnabled,
                                                hashed_string_view{labels[u8(kind)]}))
                                        {
                                            m_enabledAttributesMask.assign(kind, isEnabled);
                                        }

                                        if (isEnabled)
                                        {
                                            ++activeColumns;
                                        }
                                    }
                                }
                            }

                            const ui::layout_id vtxScrollId = uiCtx.make_id("vtx_scroll");
                            {
                                auto vtxScroll = ui::scroll_area(uiCtx,
                                    vtxScrollId,
                                    {
                                        .backgroundColor = t.windowBg,
                                        .borderColor = t.border,
                                        .borderWidth = 1.f,
                                        .padding = {4.f, 14.f, 4.f, 4.f},
                                        .gap = 0.f,
                                        .width = ui::percent_size(1.f),
                                        .height = ui::fixed_size(260.f),
                                    });

                                const u32 vertexCount = mesh.get_vertex_count();
                                constexpr f32 rowH = 20.f;
                                const f32 scrollY = uiCtx.get_scroll_offset(vtxScrollId).y;
                                const u32 firstRow = u32(max(0.f, scrollY / rowH));
                                const u32 visibleCount = 16u;
                                const u32 lastRow = min(vertexCount, firstRow + visibleCount);

                                if (firstRow > 0)
                                {
                                    auto topPad = ui::container_builder{}
                                                      .width(ui::percent_size(1.f))
                                                      .height(ui::fixed_size(f32(firstRow) * rowH))
                                                      .build(uiCtx.get_layout());
                                }

                                if (ui::begin_table(uiCtx, uiCtx.make_id("vtx_tbl"), activeColumns))
                                {
                                    ui::table_setup_column(uiCtx, 0, "Vertex"_hsv, 0.f, 55.f);

                                    u32 setupCol = 1;
                                    for (const attribute_kind kind : enum_range<attribute_kind>{})
                                    {
                                        if (is_vertex_attribute(kind) && mesh.has_attribute(kind) &&
                                            m_enabledAttributesMask.contains(kind))
                                        {
                                            ui::table_setup_column(
                                                uiCtx, setupCol++, hashed_string_view{labels[u8(kind)]}, 1.f);
                                        }
                                    }

                                    if (firstRow == 0)
                                    {
                                        ui::table_headers_row(uiCtx);
                                    }

                                    for (u32 row = firstRow; row < lastRow; ++row)
                                    {
                                        ui::table_next_row(uiCtx);
                                        ui::table_set_column_index(uiCtx, 0);
                                        builder.clear().format("{}", row);
                                        ui::label(uiCtx,
                                            {},
                                            builder.as<hashed_string_view>(),
                                            {.textColor = t.textDisabled});

                                        u32 currentCol = 1;
                                        for (const attribute_kind kind : enum_range<attribute_kind>{})
                                        {
                                            if (is_vertex_attribute(kind) && mesh.has_attribute(kind) &&
                                                m_enabledAttributesMask.contains(kind))
                                            {
                                                ui::table_set_column_index(uiCtx, currentCol++);

                                                const auto bytes = mesh.get_attribute(kind);
                                                const auto format = mesh.get_attribute_format(kind);

                                                builder.clear();
                                                format_element(builder, bytes.data(), format, row);
                                                ui::label(uiCtx, {}, builder.as<hashed_string_view>());
                                            }
                                        }
                                    }

                                    ui::end_table(uiCtx);
                                }

                                if (lastRow < vertexCount)
                                {
                                    auto botPad = ui::container_builder{}
                                                      .width(ui::percent_size(1.f))
                                                      .height(ui::fixed_size(f32(vertexCount - lastRow) * rowH))
                                                      .build(uiCtx.get_layout());
                                }
                            }
                        }
                    }
                }

                m_uiHost.end_frame(*m_frameGraph);
            }
        }

        ImGui::End();

        ImGui::PopStyleVar(2);

        return isOpen;
    }

    expected<> mesh_inspector::open(
        window_manager& wm, const resource_registry& resourceRegistry, window_handle parent, uuid resourceId)
    {
        const auto h = wm.create_child_window<mesh_inspector_window>(parent, {}, {}, resourceRegistry, resourceId);

        if (!h)
        {
            return "Editor operation failed"_err;
        }

        m_editor = h;

        return no_error;
    }

    void mesh_inspector::close(window_manager& wm)
    {
        wm.destroy_window(m_editor);
        m_editor = {};
    }

    window_handle mesh_inspector::get_window() const
    {
        return m_editor;
    }
}