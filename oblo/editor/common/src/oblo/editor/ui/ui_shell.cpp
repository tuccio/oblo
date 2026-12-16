#include <oblo/editor/ui/ui_shell.hpp>

#include <oblo/renderer/graph/frame_graph.hpp>
#include <oblo/renderer/graph/frame_graph_registry.hpp>
#include <oblo/ui/renderer/ui_layout_graph.hpp>
#include <oblo/ui/renderer/ui_layout_render_node.hpp>

#include <cstdio>

namespace oblo::editor
{
    bool ui_shell::init(frame_graph& fg)
    {
        if (m_initialized)
        {
            return true;
        }

        if (!m_ui.init())
        {
            return false;
        }

        frame_graph_registry registry;
        registry.register_node<ui_layout_render_node>();
        registry.register_node<ui_external_image_push_node>();

        m_graphTemplate = ui_layout_view::create(registry);
        m_pushImageTemplate = ui_external_image_push_view::create(registry);
        m_subgraph = fg.instantiate(m_graphTemplate);
        m_initialized = true;
        return true;
    }

    void ui_shell::shutdown(frame_graph& fg)
    {
        if (!m_initialized)
        {
            return;
        }

        for (const auto h : m_pushSubgraphs)
        {
            fg.remove(h);
        }
        m_pushSubgraphs.clear();

        if (m_subgraph)
        {
            fg.remove(m_subgraph);
            m_subgraph = {};
        }

        m_atlasCache.clear();
        m_ui.shutdown();
        m_initialized = false;
    }

    bool ui_shell::load_layout_from_file(cstring_view path)
    {
        FILE* f = std::fopen(path.c_str(), "rb");
        if (!f)
        {
            return false;
        }
        std::fseek(f, 0, SEEK_END);
        const long sz = std::ftell(f);
        std::fseek(f, 0, SEEK_SET);
        if (sz <= 0 || sz > 1024 * 1024)
        {
            std::fclose(f);
            return false;
        }
        dynamic_array<char> content;
        content.resize(usize(sz));
        const usize readBytes = std::fread(content.data(), 1, usize(sz), f);
        std::fclose(f);
        if (readBytes != usize(sz))
        {
            return false;
        }
        return m_dockSpace.load_layout(string_view{content.data(), content.size()});
    }

    bool ui_shell::save_layout_to_file(cstring_view path) const
    {
        string_builder out;
        m_dockSpace.save_layout(out);
        FILE* f = std::fopen(path.c_str(), "wb");
        if (!f)
        {
            return false;
        }
        const usize written = std::fwrite(out.data(), 1, out.size(), f);
        std::fclose(f);
        return written == out.size();
    }

    void ui_shell::begin_frame(frame_graph& fg, span<const input_event> events, time dt, vec2u resolution, f32 dpiScale)
    {
        for (const auto h : m_pushSubgraphs)
        {
            fg.remove(h);
        }
        m_pushSubgraphs.clear();

        m_resolution = {max(resolution.x, 1u), max(resolution.y, 1u)};
        m_dtSeconds = to_f32_seconds(dt);
        m_dockAreaActive = false;

        const f32 scale = dpiScale > 0.25f ? dpiScale : 1.f;
        m_ui.begin_frame(events, dt, {f32(m_resolution.x) / scale, f32(m_resolution.y) / scale}, scale);

        const ui::container_descriptor rootDesc{
            .elementId = m_ui.make_id("oblo_shell_root"),
            .direction = ui::layout_direction::top_to_bottom,
            .width = ui::percent_size(1.f),
            .height = ui::percent_size(1.f),
            .backgroundColor = m_ui.get_theme().windowBg,
        };
        ui::begin_container(m_ui.get_layout(), rootDesc);
    }

    void ui_shell::begin_dock_area(f32 topOffset)
    {
        const f32 scale = m_ui.dpi_scale();
        const f32 logicalW = f32(m_resolution.x) / scale;
        const f32 logicalH = f32(m_resolution.y) / scale;
        const f32 h = max(logicalH - topOffset, 1.f);
        m_dockSpace.begin_dock_space(m_ui, {0.f, topOffset, logicalW, h});
        m_dockAreaActive = true;
    }

    bool ui_shell::begin_panel(
        hashed_string_view panelId, string_view title, bool* pOpen, ui::dock_zone defaultZone, vec2 defaultSize)
    {
        const ui::layout_id id{u32(panelId.hash())};

        if (!m_dockSpace.find_panel_leaf(id) && !m_dockSpace.is_floating(id))
        {
            if (m_panelTitles.contains(id))
            {
                // Panel was previously registered and closed by the user.
                m_panelTitles.erase(id);
                if (pOpen)
                {
                    *pOpen = false;
                }
                return false;
            }

            auto [it, _] = m_panelTitles.emplace(id, string{title});
            if (defaultZone == ui::dock_zone::none)
            {
                const f32 scale = m_ui.dpi_scale();
                const f32 logicalW = f32(m_resolution.x) / scale;
                const f32 logicalH = f32(m_resolution.y) / scale;
                const f32 w = min(defaultSize.x, max(320.f, logicalW - 64.f));
                const f32 h = min(defaultSize.y, max(240.f, logicalH - 80.f));
                m_dockSpace.set_panel_info(id, hashed_string_view{string_view{it->second}}, pOpen != nullptr);
                m_dockSpace.undock_panel(id, {(logicalW - w) * 0.5f, max(32.f, (logicalH - h) * 0.5f), w, h});
            }
            else
            {
                const h32<ui::dock_node> rootLeaf = m_dockSpace.root();
                m_dockSpace.add_panel(id,
                    hashed_string_view{string_view{it->second}},
                    rootLeaf,
                    defaultZone,
                    pOpen != nullptr);
            }
        }
        else if (!m_panelTitles.contains(id))
        {
            // Panel was restored from a saved layout file; bind its title now.
            auto [it, _] = m_panelTitles.emplace(id, string{title});
            m_dockSpace.set_panel_info(id, hashed_string_view{string_view{it->second}}, pOpen != nullptr);
        }

        for (const auto& vis : m_dockSpace.get_visible_panels())
        {
            if (vis.panelId == id)
            {
                m_currentPanelRect = vis.contentRect;
                const ui::container_descriptor desc{
                    .elementId = ui::layout_id{id.value ^ 0x4B1D9F3Au},
                    .direction = ui::layout_direction::top_to_bottom,
                    .width = ui::fixed_size(max(vis.contentRect.width, 1.f)),
                    .height = ui::fixed_size(max(vis.contentRect.height, 1.f)),
                    .backgroundColor = m_ui.get_theme().panelBg,
                    .floating =
                        {
                            .anchorPoint = ui::alignment::top_left(),
                            .selfPoint = ui::alignment::top_left(),
                            .offset = {vis.contentRect.x, vis.contentRect.y},
                            .layer = vis.zOrder.layer,
                            .layerGroup = vis.zOrder.group,
                            .localOffset = vis.zOrder.local,
                            .ignoreParentClip = true,
                            .anchorToViewport = true,
                        },
                    .isFloating = true,
                    .clipChildren = true,
                };
                ui::begin_container(m_ui.get_layout(), desc);
                m_ui.push_id(id.value);
                return true;
            }
        }

        return false;
    }

    void ui_shell::end_panel()
    {
        m_ui.pop_id();
        ui::end_container(m_ui.get_layout());
    }

    void ui_shell::remove_panel(hashed_string_view panelId)
    {
        const ui::layout_id id{u32(panelId.hash())};
        m_dockSpace.close_panel(id);
        m_panelTitles.erase(id);
    }

    h32<ui::texture> ui_shell::add_external_image(
        frame_graph& fg, h32<frame_graph_subgraph> subgraph, string_view output)
    {
        const u32 slot = m_pushSubgraphs.size32();
        const auto pushGraph = fg.instantiate(m_pushImageTemplate);

        fg.connect(subgraph, output, pushGraph, ui_external_image_push_view::InTexture);
        fg.set_input(pushGraph, ui_external_image_push_view::InSlot, slot).assert_value();
        fg.connect(pushGraph, ui_external_image_push_view::OutImageSink, m_subgraph, ui_layout_view::InExternalImages);

        m_pushSubgraphs.push_back(pushGraph);
        return make_external_texture_id(slot);
    }

    void ui_shell::end_frame(frame_graph& fg)
    {
        if (m_dockAreaActive)
        {
            m_dockSpace.end_dock_space(m_ui);
            m_dockAreaActive = false;
        }

        ui::end_container(m_ui.get_layout());
        m_ui.end_frame();

        fg.set_input(m_subgraph, ui_layout_view::InResolution, m_resolution).assert_value();
        fg.set_input(m_subgraph, ui_layout_view::InDrawCommands, m_ui.get_draw_commands()).assert_value();
        fg.set_input(m_subgraph, ui_layout_view::InTextures, m_ui.get_textures()).assert_value();
        fg.set_input(m_subgraph, ui_layout_view::InTextureCommands, m_ui.get_texture_commands()).assert_value();
        fg.set_input(m_subgraph, ui_layout_view::InAtlasCache, &m_atlasCache).assert_value();
    }
}
