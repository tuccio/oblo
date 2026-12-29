#include <IconsFontAwesome6.h>

#include <oblo/asset/any_asset.hpp>
#include <oblo/asset/asset_registry.hpp>
#include <oblo/asset/import/file_importer.hpp>
#include <oblo/asset/import/import_artifact.hpp>
#include <oblo/asset/import/import_context.hpp>
#include <oblo/asset/providers/native_asset_provider.hpp>
#include <oblo/core/allocation_helpers.hpp>
#include <oblo/core/filesystem/file.hpp>
#include <oblo/core/filesystem/filesystem.hpp>
#include <oblo/core/formatters/uuid_formatter.hpp>
#include <oblo/core/frame_allocator.hpp>
#include <oblo/core/service_registry.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/core/uuid_generator.hpp>
#include <oblo/editor/providers/asset_editor_provider.hpp>
#include <oblo/editor/providers/inspector_extension_provider.hpp>
#include <oblo/editor/service_context.hpp>
#include <oblo/editor/services/asset_editor.hpp>
#include <oblo/editor/ui/orbit_preview_viewport.hpp>
#include <oblo/editor/ui/ui_shell.hpp>
#include <oblo/graphics/components/particle_emitter_component.hpp>
#include <oblo/log/log.hpp>
#include <oblo/modules/module_initializer.hpp>
#include <oblo/modules/module_interface.hpp>
#include <oblo/modules/module_manager.hpp>
#include <oblo/modules/utility/registration.hpp>
#include <oblo/nodes/common/input_node.hpp>
#include <oblo/nodes/editor/node_editor.hpp>
#include <oblo/nodes/node_graph_registry.hpp>
#include <oblo/particles/particle_asset.hpp>
#include <oblo/particles/particle_emitter_runtime.hpp>
#include <oblo/particles/particle_graph_compiler.hpp>
#include <oblo/particles/particle_nodes.hpp>
#include <oblo/particles/particle_resources.hpp>
#include <oblo/properties/property_value_wrapper.hpp>
#include <oblo/properties/serialization/data_document.hpp>
#include <oblo/renderer/data/camera_buffer.hpp>
#include <oblo/renderer/data/particle_emitter_data.hpp>
#include <oblo/renderer/graph/frame_graph.hpp>
#include <oblo/renderer/graph/frame_graph_registry.hpp>
#include <oblo/renderer/templates/graph_templates.hpp>
#include <oblo/resource/resource_ptr.hpp>
#include <oblo/resource/resource_registry.hpp>
#include <oblo/vulkan/compiler/compiler_module.hpp>
#include <oblo/vulkan/compiler/shader_compiler.hpp>

namespace oblo::editor
{
    namespace
    {
        struct compiled_preview_spirv
        {
            dynamic_array<byte> spawn;
            dynamic_array<byte> update;
            dynamic_array<byte> renderVert;
            dynamic_array<byte> renderFrag;
            bool valid{false};
        };

        bool compile_particle_stage_spirv(vk::shader_compiler& slang,
            const vk::shader_source_module& particleModule,
            cstring_view shaderPath,
            vk::shader_stage stage,
            dynamic_array<byte>& outSpirv,
            string* outError = nullptr)
        {
            auto* const alloc = get_global_allocator();

            const vk::shader_preprocessor_options prepOpts{
                .extraModules = {&particleModule, 1},
            };

            auto result = slang.preprocess_from_file(*alloc, shaderPath, stage, prepOpts);
            if (!result.has_errors())
            {
                result = slang.compile(std::move(result), {});
            }

            if (result.has_errors())
            {
                if (outError)
                {
                    *outError = string{result.get_error_message()};
                }
                else
                {
                    log::error("Particle shader compile failed ({}):\n{}", shaderPath, result.get_error_message());
                }
                return false;
            }

            const auto bytes = as_bytes(result.get_spirv());
            outSpirv.assign(bytes.begin(), bytes.end());
            return true;
        }

        class particle_graph_importer final : public file_importer
        {
            static constexpr cstring_view artifact_manifest = "particle_system.json";
            static constexpr cstring_view artifact_spawn = "spawn.spirv";
            static constexpr cstring_view artifact_update = "update.spirv";
            static constexpr cstring_view artifact_render_vert = "render_vert.spirv";
            static constexpr cstring_view artifact_render_frag = "render_frag.spirv";

            enum class artifact_slot : u32
            {
                manifest,
                spawn,
                update,
                render_vert,
                render_frag,
                enum_max,
            };

        public:
            explicit particle_graph_importer(const node_graph_registry& registry) : m_registry{registry} {}

            bool init(const import_config& config, import_preview& preview) override
            {
                m_source = config.sourceFile;

                const usize base = preview.nodes.size();
                preview.nodes.resize(base + usize(artifact_slot::enum_max));

                preview.nodes[base + usize(artifact_slot::manifest)] = {
                    .artifactType = resource_type<compiled_particle_system>,
                    .name = string{artifact_manifest},
                };
                preview.nodes[base + usize(artifact_slot::spawn)] = {
                    .artifactType = resource_type<compiled_shader_blob>,
                    .name = string{artifact_spawn},
                };
                preview.nodes[base + usize(artifact_slot::update)] = {
                    .artifactType = resource_type<compiled_shader_blob>,
                    .name = string{artifact_update},
                };
                preview.nodes[base + usize(artifact_slot::render_vert)] = {
                    .artifactType = resource_type<compiled_shader_blob>,
                    .name = string{artifact_render_vert},
                };
                preview.nodes[base + usize(artifact_slot::render_frag)] = {
                    .artifactType = resource_type<compiled_shader_blob>,
                    .name = string{artifact_render_frag},
                };
                return true;
            }

            bool import(import_context ctx) override
            {
                const span configs = ctx.get_import_node_configs();

                if (configs.size() < usize(artifact_slot::enum_max))
                {
                    return false;
                }

                particle_graph pg;

                if (!load(pg, m_registry, m_source))
                {
                    return false;
                }

                const particle_graph_compiler graphCompiler;
                const auto generated = graphCompiler.compile(pg.graph);

                if (!generated)
                {
                    log::error("Failed to compile particle graph '{}': {}", m_source, generated.error().message);
                    return false;
                }

                auto* const compilerMod = module_manager::get().find<vk::compiler_module>();
                unique_ptr<vk::shader_compiler> slang =
                    compilerMod ? compilerMod->make_slang_compiler() : unique_ptr<vk::shader_compiler>{};

                if (slang)
                {
                    const string_view includeDirs[] = {"./vulkan/shaders"};
                    slang->init({.includeDirectories = includeDirs});
                }

                const vk::shader_source_module particleModule{
                    .name = "particle_graph",
                    .source = generated->slangSource.as<string_view>(),
                };

                compiled_particle_system compiled;
                compiled.desc = pg.desc;
                compiled.variables = pg.graph.get_inputs();

                const auto compileStage = [&](artifact_slot slot,
                                              cstring_view artifactName,
                                              cstring_view shaderPath,
                                              vk::shader_stage stage,
                                              resource_ref<compiled_shader_blob>& outRef) -> bool
                {
                    const auto& nodeCfg = configs[usize(slot)];
                    if (!nodeCfg.enabled)
                    {
                        return true;
                    }

                    if (!slang)
                    {
                        log::error("No Slang compiler available to bake particle shader '{}'", shaderPath);
                        return false;
                    }

                    auto* const alloc = get_global_allocator();

                    const vk::shader_preprocessor_options prepOpts{
                        .extraModules = {&particleModule, 1},
                    };

                    auto result = slang->preprocess_from_file(*alloc, shaderPath, stage, prepOpts);
                    if (!result.has_errors())
                    {
                        result = slang->compile(std::move(result), {});
                    }

                    if (result.has_errors())
                    {
                        log::error("Particle shader compile failed ({}):\n{}", shaderPath, result.get_error_message());
                        return false;
                    }

                    string_builder destination;
                    ctx.get_output_path(nodeCfg.id, destination);

                    if (!filesystem::create_directories(destination))
                    {
                        return false;
                    }

                    destination.append_path(artifactName);

                    if (!filesystem::write_file(destination,
                            as_bytes(result.get_spirv()),
                            filesystem::write_mode::binary))
                    {
                        return false;
                    }

                    auto& artifact = m_artifacts.emplace_back();
                    artifact.id = nodeCfg.id;
                    artifact.name = artifactName;
                    artifact.path = destination.as<string>();
                    artifact.type = resource_type<compiled_shader_blob>;
                    outRef.id = nodeCfg.id;
                    return true;
                };

                if (!compileStage(artifact_slot::spawn,
                        artifact_spawn,
                        "./vulkan/shaders/particles/particle_spawn.slang",
                        vk::shader_stage::compute,
                        compiled.vulkanSpirv.spawn) ||
                    !compileStage(artifact_slot::update,
                        artifact_update,
                        "./vulkan/shaders/particles/particle_update.slang",
                        vk::shader_stage::compute,
                        compiled.vulkanSpirv.update) ||
                    !compileStage(artifact_slot::render_vert,
                        artifact_render_vert,
                        "./vulkan/shaders/particles/particle_render.vert.slang",
                        vk::shader_stage::vertex,
                        compiled.vulkanSpirv.renderVert) ||
                    !compileStage(artifact_slot::render_frag,
                        artifact_render_frag,
                        "./vulkan/shaders/particles/particle_render.frag.slang",
                        vk::shader_stage::fragment,
                        compiled.vulkanSpirv.renderFrag))
                {
                    return false;
                }

                const auto& manifestNode = configs[usize(artifact_slot::manifest)];

                if (manifestNode.enabled)
                {
                    string_builder destination;
                    ctx.get_output_path(manifestNode.id, destination);

                    if (!filesystem::create_directories(destination))
                    {
                        return false;
                    }

                    destination.append_path(artifact_manifest);

                    if (!save(compiled, destination))
                    {
                        return false;
                    }

                    auto& artifact = m_artifacts.emplace_back();
                    artifact.id = manifestNode.id;
                    artifact.name = artifact_manifest;
                    artifact.path = destination.as<string>();
                    artifact.type = resource_type<compiled_particle_system>;
                }

                m_sourceFiles.emplace_back(m_source);
                return true;
            }

            file_import_results get_results() override
            {
                return {
                    .artifacts = m_artifacts,
                    .sourceFiles = m_sourceFiles,
                };
            }

        private:
            const node_graph_registry& m_registry;
            string m_source;
            dynamic_array<import_artifact> m_artifacts;
            dynamic_array<string> m_sourceFiles;
        };

        class particle_graph_provider final : public native_asset_provider
        {
        public:
            explicit particle_graph_provider(const node_graph_registry& registry) : m_registry{registry} {}

            void fetch(deque<native_asset_descriptor>& out) const override
            {
                out.push_back({
                    .typeUuid = asset_type<particle_graph>,
                    .typeId = get_type_id<particle_graph>(),
                    .fileExtension = particle_graph::file_extension,
                    .create =
                        [](const any& userdata)
                    {
                        auto* const* const registry = userdata.as<const node_graph_registry*>();

                        if (!registry || !*registry)
                        {
                            return any_asset{};
                        }

                        particle_graph pg;
                        pg.graph.init(**registry);
                        return any_asset{std::move(pg)};
                    },
                    .load = [](any_asset& asset, cstring_view source, const any& userdata) -> expected<>
                    {
                        auto* const* const registry = userdata.as<const node_graph_registry*>();

                        if (!registry || !*registry)
                        {
                            return "Missing node_graph_registry userdata"_err;
                        }

                        particle_graph pg;

                        if (const auto res = load(pg, **registry, source); !res)
                        {
                            return res.error();
                        }

                        asset.emplace<particle_graph>(std::move(pg));
                        return no_error;
                    },
                    .save = [](const any_asset& asset, cstring_view destination, cstring_view, const any&) -> expected<>
                    {
                        auto* const pg = asset.as<particle_graph>();

                        if (!pg)
                        {
                            return "Not a particle_graph"_err;
                        }

                        return save(*pg, destination);
                    },
                    .createImporter = [](const any& userdata) -> unique_ptr<file_importer>
                    {
                        auto* const* const registry = userdata.as<const node_graph_registry*>();
                        return allocate_unique<particle_graph_importer>(**registry);
                    },
                    .userdata = make_any<const node_graph_registry*>(&m_registry),
                });
            }

        private:
            const node_graph_registry& m_registry;
        };

        class particle_graph_window
        {
        public:
            particle_graph_window(asset_registry& assetRegistry, uuid assetId) :
                m_assetRegistry{assetRegistry}, m_assetId{assetId}
            {
                string_builder sb;
                sb.format("particle_editor_{}", assetId);
                m_panelId = sb.as<string>();
                m_title = "Particle Graph";
            }

            ~particle_graph_window()
            {
                if (m_frameGraph && m_previewGraph)
                {
                    m_frameGraph->remove(m_previewGraph);
                    m_previewGraph = {};
                }
            }

            bool init(const window_update_context&)
            {
                auto asset = m_assetRegistry.load_asset(m_assetId);

                if (!asset)
                {
                    return false;
                }

                m_asset = std::move(*asset);
                auto* const pg = m_asset.as<particle_graph>();

                if (!pg)
                {
                    return false;
                }

                m_editor.init(pg->graph);
                m_previewNodeRegistry = create_frame_graph_registry();
                compile_preview();
                return true;
            }

            bool update(const window_update_context& ctx)
            {
                bool isOpen = true;
                auto* const shell = ctx.services.find<ui_shell>();

                if (!shell)
                {
                    return isOpen;
                }

                const hashed_string_view panelId{m_panelId};

                if (shell->begin_panel(panelId, m_title, &isOpen, ui::dock_zone::none, {960.f, 640.f}))
                {
                    ui::context& u = shell->ui();
                    const ui::theme& t = u.get_theme();
                    const ui::rect panelRect = shell->current_panel_rect();
                    constexpr f32 barH = 32.f;

                    {
                        auto bar = ui::container_builder{}
                                       .direction(ui::layout_direction::left_to_right)
                                       .width(ui::percent_size(1.f))
                                       .height(ui::fixed_size(barH))
                                       .background_color(t.panelBg)
                                       .padding({8.f, 8.f, 0.f, 0.f})
                                       .gap(6.f)
                                       .align_y(ui::alignment_y::center)
                                       .build(u.get_layout());

                        const auto toolbarButton = [&](ui::layout_id id, hashed_string_view label, bool active) -> bool
                        {
                            const bool hov = u.is_hovered(id);
                            const bool pressed = u.is_active(id);

                            const ui::color bg = active
                                ? ui::color{t.accent.r, t.accent.g, t.accent.b, hov ? 0.28f : 0.20f}
                                : (pressed ? t.frameBgActive
                                           : (hov ? t.frameBgHovered : ui::color{1.f, 1.f, 1.f, 0.04f}));
                            const ui::color border = active ? ui::color{t.accent.r, t.accent.g, t.accent.b, 0.55f}
                                                            : (hov ? ui::color{1.f, 1.f, 1.f, 0.16f} : t.border);
                            const ui::color fg = (active || hov) ? t.text : t.textDisabled;

                            {
                                auto pill = ui::container_builder{}
                                                .id(id)
                                                .direction(ui::layout_direction::left_to_right)
                                                .width(ui::fit_size())
                                                .height(ui::fixed_size(22.f))
                                                .background_color(bg)
                                                .border_color(border)
                                                .border_width(1.f)
                                                .corner_radius(5.f)
                                                .padding({10.f, 10.f, 0.f, 0.f})
                                                .align_y(ui::alignment_y::center)
                                                .build(u.get_layout());

                                ui::label(u, {}, label, {.textColor = fg});
                            }

                            return u.was_clicked(id);
                        };

                        if (toolbarButton(u.make_id("pe_save"), "Save"_hsv, false))
                        {
                            if (!save_asset(m_assetRegistry))
                            {
                                log::error("Failed to save particle asset {}", m_assetId);
                            }
                            else
                            {
                                compile_preview();
                            }
                        }

                        if (toolbarButton(u.make_id("pe_preview"), "Preview"_hsv, m_showPreview))
                        {
                            m_showPreview = true;

                            if (m_showPreview && !m_previewSpirv.valid)
                            {
                                compile_preview();
                            }
                        }

                        if (toolbarButton(u.make_id("pe_settings"), "Settings"_hsv, m_showSettings))
                        {
                            m_showSettings = true;
                        }

                        if (toolbarButton(u.make_id("pe_slang"), "Slang"_hsv, m_showSlang))
                        {
                            compile_preview();
                            m_showSlang = true;
                        }
                    }

                    u.draw_line({panelRect.x, panelRect.y + barH - 0.5f},
                        {panelRect.x + panelRect.width, panelRect.y + barH - 0.5f},
                        t.border,
                        1.f);

                    const ui::rect dockRect{
                        panelRect.x,
                        panelRect.y + barH,
                        panelRect.width,
                        max(panelRect.height - barH, 1.f),
                    };

                    const ui::layout_id graphPanelId = u.make_id("p_graph");
                    const ui::layout_id previewPanelId = u.make_id("p_preview");
                    const ui::layout_id settingsPanelId = u.make_id("p_settings");
                    const ui::layout_id slangPanelId = u.make_id("p_slang");

                    h32 graphLeaf = m_dockSpace.find_panel_leaf(graphPanelId);
                    if (!graphLeaf)
                    {
                        graphLeaf = m_dockSpace.add_panel(graphPanelId, "Graph"_hsv, {}, ui::dock_zone::center, false);
                    }

                    h32 previewLeaf = m_dockSpace.find_panel_leaf(previewPanelId);
                    if (m_showPreview && !previewLeaf)
                    {
                        previewLeaf = m_dockSpace.add_panel(previewPanelId,
                            "Preview"_hsv,
                            graphLeaf,
                            ui::dock_zone::left,
                            true,
                            0.28f);
                    }

                    if (m_showSettings && !m_dockSpace.find_panel_leaf(settingsPanelId))
                    {
                        if (previewLeaf)
                        {
                            m_dockSpace.add_panel(settingsPanelId,
                                "Settings"_hsv,
                                previewLeaf,
                                ui::dock_zone::bottom,
                                true,
                                0.55f);
                        }
                        else
                        {
                            m_dockSpace.add_panel(settingsPanelId,
                                "Settings"_hsv,
                                graphLeaf,
                                ui::dock_zone::left,
                                true,
                                0.28f);
                        }
                    }

                    if (m_showSlang && !m_dockSpace.find_panel_leaf(slangPanelId))
                    {
                        m_dockSpace.add_panel(slangPanelId,
                            "Generated Slang"_hsv,
                            graphLeaf,
                            ui::dock_zone::right,
                            true,
                            0.70f);
                    }

                    m_dockSpace.begin_dock_space(u, dockRect);

                    if (m_showPreview && !m_dockSpace.find_panel_leaf(previewPanelId))
                    {
                        m_showPreview = false;
                    }

                    if (m_showSettings && !m_dockSpace.find_panel_leaf(settingsPanelId))
                    {
                        m_showSettings = false;
                    }

                    if (m_showSlang && !m_dockSpace.find_panel_leaf(slangPanelId))
                    {
                        m_showSlang = false;
                    }

                    for (const auto& vp : m_dockSpace.get_visible_panels())
                    {
                        if (vp.panelId == graphPanelId)
                        {
                            m_editor.update(u, vp.contentRect);
                        }
                        else if (vp.panelId == previewPanelId && m_showPreview)
                        {
                            update_preview_panel(ctx, *shell, u, vp.contentRect);
                        }
                        else if (vp.panelId == settingsPanelId && m_showSettings)
                        {
                            auto settingsBox = ui::container_builder{}
                                                   .id(u.make_id("p_settings_panel"))
                                                   .floating({
                                                       .offset = {vp.contentRect.x, vp.contentRect.y},
                                                       .anchorToViewport = true,
                                                   })
                                                   .width(ui::fixed_size(vp.contentRect.width))
                                                   .height(ui::fixed_size(vp.contentRect.height))
                                                   .background_color(u.get_theme().panelBg)
                                                   .direction(ui::layout_direction::top_to_bottom)
                                                   .clip_children(true)
                                                   .build(u.get_layout());

                            const auto scroll = ui::scroll_area(u,
                                u.make_id("p_settings_scroll"),
                                {
                                    .width = ui::fill_size(),
                                    .height = ui::fill_size(),
                                });

                            auto* const pg = m_asset.as<particle_graph>();
                            if (pg)
                            {
                                auto& desc = pg->desc;

                                // Capacity
                                {
                                    auto row = ui::container_builder{}
                                                   .direction(ui::layout_direction::top_to_bottom)
                                                   .width(ui::percent_size(1.f))
                                                   .gap(4.f)
                                                   .build(u.get_layout());
                                    ui::label(u, {}, "Capacity"_hsv, {.textColor = t.textDisabled});
                                    i64 cap = i64(desc.capacity);
                                    if (ui::drag_int(u,
                                            u.make_id("ps_capacity"),
                                            cap,
                                            16.f,
                                            1,
                                            1000000,
                                            ui::percent_size(1.f)))
                                    {
                                        desc.capacity = u32(max<i64>(1, cap));
                                    }
                                }

                                // Blend Mode
                                {
                                    auto row = ui::container_builder{}
                                                   .direction(ui::layout_direction::top_to_bottom)
                                                   .width(ui::percent_size(1.f))
                                                   .gap(4.f)
                                                   .build(u.get_layout());
                                    ui::label(u, {}, "Blend Mode"_hsv, {.textColor = t.textDisabled});

                                    const hashed_string_view blendOptions[] = {"Alpha"_hsv, "Additive"_hsv};
                                    u32 blendIdx = u32(desc.blendMode);
                                    if (ui::radio_switch(u, u.make_id("ps_blend"), blendOptions, blendIdx))
                                    {
                                        desc.blendMode = static_cast<particle_blend_mode>(blendIdx);
                                    }
                                }

                                // Shape
                                {
                                    auto row = ui::container_builder{}
                                                   .direction(ui::layout_direction::top_to_bottom)
                                                   .width(ui::percent_size(1.f))
                                                   .gap(4.f)
                                                   .build(u.get_layout());
                                    ui::label(u, {}, "Shape"_hsv, {.textColor = t.textDisabled});

                                    const hashed_string_view shapeOptions[] = {"Soft"_hsv, "Circle"_hsv, "Rect"_hsv};
                                    u32 shapeIdx = u32(desc.shape);
                                    if (ui::radio_switch(u, u.make_id("ps_shape"), shapeOptions, shapeIdx))
                                    {
                                        desc.shape = static_cast<particle_shape>(shapeIdx);
                                    }
                                }

                                // Alignment
                                {
                                    auto row = ui::container_builder{}
                                                   .direction(ui::layout_direction::top_to_bottom)
                                                   .width(ui::percent_size(1.f))
                                                   .gap(4.f)
                                                   .build(u.get_layout());
                                    ui::label(u, {}, "Alignment"_hsv, {.textColor = t.textDisabled});

                                    const hashed_string_view alignOptions[] = {"Billboard"_hsv, "Velocity"_hsv};
                                    u32 alignIdx = u32(desc.alignment);
                                    if (ui::radio_switch(u, u.make_id("ps_align"), alignOptions, alignIdx))
                                    {
                                        desc.alignment = static_cast<particle_alignment>(alignIdx);
                                    }
                                }

                                if (desc.alignment == particle_alignment::velocity_stretched)
                                {
                                    auto row = ui::container_builder{}
                                                   .direction(ui::layout_direction::top_to_bottom)
                                                   .width(ui::percent_size(1.f))
                                                   .gap(4.f)
                                                   .build(u.get_layout());
                                    ui::label(u, {}, "Stretch Factor"_hsv, {.textColor = t.textDisabled});
                                    ui::drag_float(u,
                                        u.make_id("ps_stretch"),
                                        desc.stretchFactor,
                                        0.01f,
                                        0.f,
                                        5.f,
                                        ui::percent_size(1.f));
                                }

                                // Soft Fade Distance
                                {
                                    auto row = ui::container_builder{}
                                                   .direction(ui::layout_direction::top_to_bottom)
                                                   .width(ui::percent_size(1.f))
                                                   .gap(4.f)
                                                   .build(u.get_layout());
                                    ui::label(u, {}, "Soft Fade Distance"_hsv, {.textColor = t.textDisabled});
                                    ui::drag_float(u,
                                        u.make_id("ps_soft_fade"),
                                        desc.softFadeDistance,
                                        0.01f,
                                        0.f,
                                        10.f,
                                        ui::percent_size(1.f));
                                }

                                // Emit Light
                                ui::checkbox(u, u.make_id("ps_fog"), desc.emitLightIntoFog, "Emit Light Into Fog"_hsv);

                                // Graph Input Variables
                                {
                                    auto varsSection = ui::container_builder{}
                                                           .direction(ui::layout_direction::top_to_bottom)
                                                           .width(ui::percent_size(1.f))
                                                           .gap(6.f)
                                                           .padding({0.f, 0.f, 8.f, 0.f})
                                                           .build(u.get_layout());

                                    // Header row: label + "+ Add Variable" popup button
                                    const ui::layout_id addVarBtnId = u.make_id("var_add_btn");
                                    const ui::layout_id addVarPopupId = u.make_id("var_add_popup");

                                    {
                                        auto sectionHdr = ui::container_builder{}
                                                              .direction(ui::layout_direction::left_to_right)
                                                              .width(ui::percent_size(1.f))
                                                              .align_y(ui::alignment_y::center)
                                                              .build(u.get_layout());

                                        ui::label(u, {}, "Variables"_hsv, {.textColor = t.text});

                                        auto spacer =
                                            ui::container_builder{}.width(ui::fill_size()).build(u.get_layout());

                                        if (ui::button(u, addVarBtnId, hashed_string_view{ICON_FA_PLUS " Add"}))
                                        {
                                            m_newVarName[0] = '\0';
                                            m_newVarNameLen = 0;
                                            ui::open_popup(u, addVarPopupId);
                                        }
                                    }

                                    if (ui::begin_popup_anchored(u,
                                            addVarPopupId,
                                            addVarBtnId,
                                            ui::alignment::bottom_right(),
                                            ui::alignment::top_right(),
                                            {0.f, 4.f}))
                                    {
                                        auto popupBody = ui::container_builder{}
                                                             .direction(ui::layout_direction::top_to_bottom)
                                                             .width(ui::fixed_size(200.f))
                                                             .padding({8.f, 8.f, 8.f, 8.f})
                                                             .gap(6.f)
                                                             .build(u.get_layout());

                                        ui::text_input(u,
                                            u.make_id("var_new_name"),
                                            m_newVarName,
                                            m_newVarNameLen,
                                            u32(sizeof(m_newVarName)),
                                            "Variable name"_hsv,
                                            {.width = ui::percent_size(1.f)});

                                        const hashed_string_view typeOpts[] = {
                                            "f32"_hsv,
                                            "i32"_hsv,
                                            "u32"_hsv,
                                            "bool"_hsv,
                                            "vec2"_hsv,
                                            "vec3"_hsv,
                                            "vec4"_hsv,
                                            "color"_hsv,
                                        };

                                        for (u32 ti = 0; ti < 8; ++ti)
                                        {
                                            if (ui::selectable(u,
                                                    u.make_id(100u + ti),
                                                    typeOpts[ti],
                                                    m_newVarTypeIdx == ti))
                                            {
                                                m_newVarTypeIdx = ti;
                                            }
                                        }

                                        if (ui::button(u,
                                                u.make_id("var_create_confirm"),
                                                "Create"_hsv,
                                                {.width = ui::percent_size(1.f)}))
                                        {
                                            if (m_newVarNameLen > 0)
                                            {
                                                graph_input_desc newDesc{};
                                                newDesc.id = uuid_system_generator{}.generate();
                                                newDesc.name = string{string_view{m_newVarName, m_newVarNameLen}};
                                                switch (m_newVarTypeIdx)
                                                {
                                                case 0:
                                                    newDesc.kind = node_primitive_kind::f32;
                                                    break;
                                                case 1:
                                                    newDesc.kind = node_primitive_kind::i32;
                                                    break;
                                                case 2:
                                                    newDesc.kind = node_primitive_kind::u32;
                                                    break;
                                                case 3:
                                                    newDesc.kind = node_primitive_kind::boolean;
                                                    break;
                                                case 4:
                                                    newDesc.kind = node_primitive_kind::vec2;
                                                    break;
                                                case 5:
                                                    newDesc.kind = node_primitive_kind::vec3;
                                                    break;
                                                case 6:
                                                    newDesc.kind = node_primitive_kind::vec4;
                                                    break;
                                                case 7:
                                                    newDesc.kind = node_primitive_kind::vec4;
                                                    newDesc.hint = graph_input_hint::color;
                                                    newDesc.defaultValue =
                                                        graph_input_value::from_vec4({1.f, 1.f, 1.f, 1.f});
                                                    break;
                                                default:
                                                    break;
                                                }
                                                pg->graph.add_input(std::move(newDesc));
                                                m_newVarName[0] = '\0';
                                                m_newVarNameLen = 0;
                                                ui::close_popup(u, addVarPopupId);
                                            }
                                        }

                                        ui::end_popup(u);
                                    }

                                    uuid varToRemove{};
                                    const auto& inputs = pg->graph.get_inputs();

                                    for (u32 vi = 0; vi < u32(inputs.size()); ++vi)
                                    {
                                        const auto& var = inputs[vi];
                                        auto* const mutableVar = pg->graph.find_input(var.id);
                                        if (!mutableVar)
                                        {
                                            continue;
                                        }

                                        u.push_id(vi);
                                        auto card = ui::container_builder{}
                                                        .direction(ui::layout_direction::top_to_bottom)
                                                        .width(ui::percent_size(1.f))
                                                        .gap(3.f)
                                                        .padding({6.f, 6.f, 4.f, 4.f})
                                                        .background_color({1.f, 1.f, 1.f, 0.03f})
                                                        .corner_radius(4.f)
                                                        .build(u.get_layout());

                                        {
                                            const ui::layout_id dragId = u.make_id("var_drag");
                                            auto hdr = ui::container_builder{}
                                                           .id(dragId)
                                                           .direction(ui::layout_direction::left_to_right)
                                                           .width(ui::percent_size(1.f))
                                                           .gap(4.f)
                                                           .align_y(ui::alignment_y::center)
                                                           .build(u.get_layout());

                                            if (m_renamingVarId == var.id)
                                            {
                                                const ui::layout_id renameInputId = u.make_id("var_rename_input");
                                                if (m_focusRenameVar)
                                                {
                                                    u.focus_text_input(renameInputId);
                                                    m_focusRenameVar = false;
                                                }

                                                ui::text_input(u,
                                                    renameInputId,
                                                    m_renameVarBuf,
                                                    m_renameVarLen,
                                                    u32(sizeof(m_renameVarBuf) - 1),
                                                    "Name"_hsv,
                                                    {.width = ui::fixed_size(140.f)});

                                                if (u.key_pressed_this_frame(keyboard_key::enter))
                                                {
                                                    if (m_renameVarLen > 0)
                                                    {
                                                        mutableVar->name =
                                                            string{string_view{m_renameVarBuf, m_renameVarLen}};
                                                    }
                                                    m_renamingVarId = {};
                                                }
                                                else if (u.key_pressed_this_frame(keyboard_key::escape))
                                                {
                                                    m_renamingVarId = {};
                                                }
                                            }
                                            else
                                            {
                                                ui::label(u,
                                                    {},
                                                    hashed_string_view{var.name.as<string_view>()},
                                                    {.textColor = t.text});
                                            }

                                            // Right-aligned action icons (Rename pencil + Delete trash bin)
                                            const ui::layout_id editId = u.make_id("var_edit");
                                            const ui::layout_id delId = u.make_id("var_del");
                                            const bool hovEdit = u.is_hovered(editId);
                                            const bool hovDel = u.is_hovered(delId);

                                            {
                                                auto actions = ui::container_builder{}
                                                                   .direction(ui::layout_direction::left_to_right)
                                                                   .width(ui::fit_size())
                                                                   .height(ui::fit_size())
                                                                   .gap(2.f)
                                                                   .align_y(ui::alignment_y::center)
                                                                   .floating({
                                                                       .anchorId = dragId,
                                                                       .anchorPoint = {ui::alignment_x::right,
                                                                           ui::alignment_y::center},
                                                                       .selfPoint = {ui::alignment_x::right,
                                                                           ui::alignment_y::center},
                                                                       .offset = {-2.f, 0.f},
                                                                   })
                                                                   .build(u.get_layout());

                                                {
                                                    auto editBtn =
                                                        ui::container_builder{}
                                                            .id(editId)
                                                            .width(ui::fixed_size(22.f))
                                                            .height(ui::fixed_size(22.f))
                                                            .background_color(hovEdit ? t.frameBgHovered
                                                                                      : ui::color{0.f, 0.f, 0.f, 0.f})
                                                            .corner_radius(3.f)
                                                            .align(ui::alignment::center())
                                                            .build(u.get_layout());

                                                    ui::label(u,
                                                        {},
                                                        hashed_string_view{ICON_FA_PEN},
                                                        {.textColor = hovEdit ? t.text : t.textDisabled,
                                                            .padding = {}});
                                                }

                                                {
                                                    auto delBtn =
                                                        ui::container_builder{}
                                                            .id(delId)
                                                            .width(ui::fixed_size(22.f))
                                                            .height(ui::fixed_size(22.f))
                                                            .background_color(hovDel ? t.frameBgHovered
                                                                                     : ui::color{0.f, 0.f, 0.f, 0.f})
                                                            .corner_radius(3.f)
                                                            .align(ui::alignment::center())
                                                            .build(u.get_layout());

                                                    ui::label(u,
                                                        {},
                                                        hashed_string_view{ICON_FA_TRASH},
                                                        {.textColor = hovDel ? t.text : t.textDisabled, .padding = {}});
                                                }
                                            }

                                            if (u.was_clicked(editId))
                                            {
                                                m_renamingVarId = var.id;
                                                const string_view cur = var.name.as<string_view>();
                                                m_renameVarLen = min(u32(cur.size()), u32(sizeof(m_renameVarBuf) - 1));
                                                std::memcpy(m_renameVarBuf, cur.data(), m_renameVarLen);
                                                m_renameVarBuf[m_renameVarLen] = '\0';
                                                m_focusRenameVar = true;
                                            }

                                            if (u.was_clicked(delId))
                                            {
                                                varToRemove = var.id;
                                            }

                                            if (m_renamingVarId != var.id && u.begin_drag_drop_source(dragId))
                                            {
                                                u.set_drag_drop_payload("oblo_graph_input_uuid"_hsv,
                                                    span{reinterpret_cast<const byte*>(&var.id), sizeof(uuid)});
                                            }
                                        }

                                        switch (mutableVar->kind)
                                        {
                                        case node_primitive_kind::boolean: {
                                            bool b = mutableVar->defaultValue.as_bool();
                                            if (ui::checkbox(u, u.make_id("var_b"), b, "Default"_hsv))
                                            {
                                                mutableVar->defaultValue = graph_input_value::from_bool(b);
                                            }
                                            break;
                                        }
                                        case node_primitive_kind::i32: {
                                            i64 v = mutableVar->defaultValue.as_i32();
                                            if (ui::drag_int(u,
                                                    u.make_id("var_i"),
                                                    v,
                                                    1.f,
                                                    -1000000,
                                                    1000000,
                                                    ui::percent_size(1.f)))
                                            {
                                                mutableVar->defaultValue = graph_input_value::from_i32(i32(v));
                                            }
                                            break;
                                        }
                                        case node_primitive_kind::u32: {
                                            i64 v = mutableVar->defaultValue.as_u32();
                                            if (ui::drag_int(u,
                                                    u.make_id("var_u"),
                                                    v,
                                                    1.f,
                                                    0,
                                                    1000000,
                                                    ui::percent_size(1.f)))
                                            {
                                                mutableVar->defaultValue =
                                                    graph_input_value::from_u32(u32(max<i64>(0, v)));
                                            }
                                            break;
                                        }
                                        case node_primitive_kind::f32:
                                            ui::drag_float(u,
                                                u.make_id("var_f"),
                                                mutableVar->defaultValue.data[0],
                                                0.01f,
                                                -10000.f,
                                                10000.f,
                                                ui::percent_size(1.f));
                                            break;
                                        case node_primitive_kind::vec2:
                                            for (u32 c = 0; c < 2; ++c)
                                            {
                                                u.push_id(c);
                                                ui::drag_float(u,
                                                    u.make_id("var_v2"),
                                                    mutableVar->defaultValue.data[c],
                                                    0.01f,
                                                    -10000.f,
                                                    10000.f,
                                                    ui::percent_size(1.f));
                                                u.pop_id();
                                            }
                                            break;
                                        case node_primitive_kind::vec3:
                                            for (u32 c = 0; c < 3; ++c)
                                            {
                                                u.push_id(c);
                                                ui::drag_float(u,
                                                    u.make_id("var_v3"),
                                                    mutableVar->defaultValue.data[c],
                                                    0.01f,
                                                    -10000.f,
                                                    10000.f,
                                                    ui::percent_size(1.f));
                                                u.pop_id();
                                            }
                                            break;
                                        case node_primitive_kind::vec4:
                                            for (u32 c = 0; c < 4; ++c)
                                            {
                                                u.push_id(c);
                                                const f32 maxVal =
                                                    mutableVar->hint == graph_input_hint::color ? 1.f : 10000.f;
                                                const f32 minVal =
                                                    mutableVar->hint == graph_input_hint::color ? 0.f : -10000.f;
                                                ui::drag_float(u,
                                                    u.make_id("var_v4"),
                                                    mutableVar->defaultValue.data[c],
                                                    0.01f,
                                                    minVal,
                                                    maxVal,
                                                    ui::percent_size(1.f));
                                                u.pop_id();
                                            }
                                            break;
                                        default:
                                            break;
                                        }

                                        u.pop_id();
                                    }

                                    if (!varToRemove.is_nil())
                                    {
                                        pg->graph.remove_input(varToRemove);
                                    }
                                }
                            }
                        }
                        else if (vp.panelId == slangPanelId && m_showSlang)
                        {
                            auto slangBox = ui::container_builder{}
                                                .id(u.make_id("p_slang_panel"))
                                                .floating({
                                                    .offset = {vp.contentRect.x, vp.contentRect.y},
                                                    .anchorToViewport = true,
                                                })
                                                .width(ui::fixed_size(vp.contentRect.width))
                                                .height(ui::fixed_size(vp.contentRect.height))
                                                .background_color(u.get_theme().panelBg)
                                                .clip_children(true)
                                                .build(u.get_layout());

                            auto scroll = ui::scroll_area(u,
                                u.make_id("p_slang_scroll"),
                                {.width = ui::percent_size(1.f), .height = ui::percent_size(1.f)});

                            if (!m_slangError.empty())
                            {
                                ui::label(u, {}, hashed_string_view{m_slangError.as<string_view>()});
                            }
                            else if (!m_slangPreview.empty())
                            {
                                string_view remaining = m_slangPreview.as<string_view>();
                                u32 lineIndex = 0;

                                while (!remaining.empty())
                                {
                                    const usize nl = remaining.find('\n');
                                    const string_view line =
                                        nl == string_view::npos ? remaining : remaining.substr(0, nl);

                                    u.push_id(lineIndex++);
                                    ui::label(u, {}, hashed_string_view{line.empty() ? string_view{" "} : line});
                                    u.pop_id();

                                    if (nl == string_view::npos)
                                    {
                                        break;
                                    }

                                    remaining = remaining.substr(nl + 1);
                                }
                            }
                            else
                            {
                                ui::label(u, {}, "Click 'Slang' to compile preview."_hsv);
                            }
                        }
                    }

                    m_dockSpace.end_dock_space(u);
                    shell->end_panel();
                }

                if (!isOpen)
                {
                    shell->remove_panel(panelId);
                }

                return isOpen;
            }

            expected<> save_asset(asset_registry& reg) const
            {
                return reg.save_asset(m_asset, m_assetId);
            }

        private:
            void update_preview_panel(
                const window_update_context& ctx, ui_shell& shell, ui::context& u, const ui::rect& rect)
            {
                const ui::theme& t = u.get_theme();
                auto* const pg = m_asset.as<particle_graph>();
                if (!pg)
                {
                    return;
                }

                constexpr f32 ctrlH = 30.f;
                const ui::rect imgRect{rect.x, rect.y + ctrlH, rect.width, max(rect.height - ctrlH, 1.f)};

                auto previewBox = ui::container_builder{}
                                      .id(u.make_id("p_preview_panel"))
                                      .floating({
                                          .offset = {rect.x, rect.y},
                                          .anchorToViewport = true,
                                      })
                                      .width(ui::fixed_size(rect.width))
                                      .height(ui::fixed_size(rect.height))
                                      .background_color(t.panelBg)
                                      .direction(ui::layout_direction::top_to_bottom)
                                      .clip_children(true)
                                      .build(u.get_layout());

                {
                    auto ctrlBar = ui::container_builder{}
                                       .direction(ui::layout_direction::left_to_right)
                                       .width(ui::percent_size(1.f))
                                       .height(ui::fixed_size(ctrlH))
                                       .padding({6.f, 6.f, 0.f, 0.f})
                                       .gap(6.f)
                                       .align_y(ui::alignment_y::center)
                                       .build(u.get_layout());

                    const auto smallBtn = [&](ui::layout_id id, hashed_string_view label, bool active) -> bool
                    {
                        const bool hov = u.is_hovered(id);
                        const ui::color bg = active ? ui::color{t.accent.r, t.accent.g, t.accent.b, 0.24f}
                                                    : (hov ? t.frameBgHovered : t.frameBg);
                        {
                            auto pill = ui::container_builder{}
                                            .id(id)
                                            .direction(ui::layout_direction::left_to_right)
                                            .width(ui::fit_size())
                                            .height(ui::fixed_size(20.f))
                                            .background_color(bg)
                                            .border_color(t.border)
                                            .border_width(1.f)
                                            .corner_radius(4.f)
                                            .padding({8.f, 8.f, 0.f, 0.f})
                                            .align_y(ui::alignment_y::center)
                                            .build(u.get_layout());
                            ui::label(u, {}, label, {.textColor = active ? t.text : t.textDisabled});
                        }
                        return u.was_clicked(id);
                    };

                    if (smallBtn(u.make_id("pp_play"), m_previewPlaying ? "Pause"_hsv : "Play"_hsv, m_previewPlaying))
                    {
                        m_previewPlaying = !m_previewPlaying;
                    }

                    if (smallBtn(u.make_id("pp_reset"), "Reset"_hsv, false))
                    {
                        m_previewRuntime = {};
                        m_previewCapacityOverride = 0;
                    }

                    if (smallBtn(u.make_id("pp_recompile"), "Recompile"_hsv, false))
                    {
                        compile_preview();
                    }

                    ui::label(u, {}, "Rate"_hsv, {.textColor = t.textDisabled});
                    ui::drag_float(u,
                        u.make_id("pp_rate"),
                        m_previewSpawnRate,
                        1.f,
                        0.f,
                        10000.f,
                        ui::fixed_size(56.f));
                }

                if (!m_frameGraph)
                {
                    m_frameGraph = ctx.services.find<frame_graph>();
                }

                if (!m_frameGraph)
                {
                    ui::label(u, {}, "Frame graph unavailable."_hsv, {.textColor = t.textDisabled});
                    return;
                }

                if (!m_previewGraph)
                {
                    const auto tmpl = asset_preview::create_particle_preview(m_previewNodeRegistry);
                    m_previewGraph = m_frameGraph->instantiate(tmpl, "Asset Preview (Particles)");
                }

                const f32 dpiScale = u.dpi_scale();
                const vec2u res{max(1u, u32(imgRect.width * dpiScale)), max(1u, u32(imgRect.height * dpiScale))};
                const camera_buffer cam = m_previewViewport.build_camera_buffer(res);
                const f32 dt = m_previewViewport.tick_dt();
                const particle_emitter_settings settings{
                    .playing = m_previewPlaying,
                    .looping = true,
                    .duration = 5.f,
                    .spawnRate = m_previewSpawnRate,
                };

                const u32 capacity = m_previewCapacityOverride > 0 ? m_previewCapacityOverride : pg->desc.capacity;
                const auto step = m_previewRuntime.step(settings, capacity, dt);

                m_previewEmitterData.clear();
                if (m_previewSpirv.valid && capacity > 0)
                {
                    m_previewEmitterData.push_back({
                        .entityId = hash_xxh32(&m_assetId, sizeof(m_assetId)),
                        .position = {0.f, 0.f, 0.f},
                        .deltaTime = m_previewPlaying ? dt : 0.f,
                        .totalTime = step.totalTime,
                        .capacity = capacity,
                        .spawnCount = m_previewPlaying ? step.spawnCount : 0u,
                        .shape = u32(pg->desc.shape),
                        .alignment = u32(pg->desc.alignment),
                        .stretchFactor = pg->desc.stretchFactor,
                        .softFadeDistance = pg->desc.softFadeDistance,
                        .additive = pg->desc.blendMode == particle_blend_mode::additive,
                        .spawnSpirv = m_previewSpirv.spawn,
                        .updateSpirv = m_previewSpirv.update,
                        .renderVertSpirv = m_previewSpirv.renderVert,
                        .renderFragSpirv = m_previewSpirv.renderFrag,
                    });
                }

                m_frameGraph->set_input(m_previewGraph, asset_preview::InResolution, res).assert_value();
                m_frameGraph->set_input(m_previewGraph, asset_preview::InCameraBuffer, cam).assert_value();
                m_frameGraph
                    ->set_input(m_previewGraph,
                        asset_preview::InParticleEmitters,
                        span<const particle_emitter_data>{m_previewEmitterData})
                    .assert_value();

                m_previewViewport
                    .draw_graph_output(shell, u, *m_frameGraph, m_previewGraph, asset_preview::OutColor, imgRect);
            }

            void compile_preview()
            {
                m_slangError.clear();
                m_slangPreview.clear();
                m_previewSpirv = {};

                auto* const pg = m_asset.as<particle_graph>();

                if (!pg)
                {
                    m_slangError = "Invalid particle_graph asset.";
                    return;
                }

                const particle_graph_compiler compiler;
                const auto compiled = compiler.compile(pg->graph);

                if (!compiled)
                {
                    m_slangError = compiled.error().message;
                    return;
                }

                m_slangPreview = compiled->slangSource;

                auto* const compilerMod = module_manager::get().find<vk::compiler_module>();
                unique_ptr<vk::shader_compiler> slang =
                    compilerMod ? compilerMod->make_slang_compiler() : unique_ptr<vk::shader_compiler>{};

                if (!slang)
                {
                    return;
                }

                const string_view includeDirs[] = {"./vulkan/shaders"};
                slang->init({.includeDirectories = includeDirs});

                const vk::shader_source_module particleModule{
                    .name = "particle_graph",
                    .source = compiled->slangSource.as<string_view>(),
                };

                string err;
                const bool ok = compile_particle_stage_spirv(*slang,
                                    particleModule,
                                    "./vulkan/shaders/particles/particle_spawn.slang",
                                    vk::shader_stage::compute,
                                    m_previewSpirv.spawn,
                                    &err) &&
                    compile_particle_stage_spirv(*slang,
                        particleModule,
                        "./vulkan/shaders/particles/particle_update.slang",
                        vk::shader_stage::compute,
                        m_previewSpirv.update,
                        &err) &&
                    compile_particle_stage_spirv(*slang,
                        particleModule,
                        "./vulkan/shaders/particles/particle_render.vert.slang",
                        vk::shader_stage::vertex,
                        m_previewSpirv.renderVert,
                        &err) &&
                    compile_particle_stage_spirv(*slang,
                        particleModule,
                        "./vulkan/shaders/particles/particle_render.frag.slang",
                        vk::shader_stage::fragment,
                        m_previewSpirv.renderFrag,
                        &err);

                m_previewSpirv.valid = ok;
                if (!ok && !err.empty())
                {
                    m_slangError = std::move(err);
                }
            }

        private:
            asset_registry& m_assetRegistry;
            uuid m_assetId;
            string m_panelId;
            string m_title;
            any_asset m_asset;
            node_editor m_editor;
            ui::dock_space m_dockSpace;
            string m_slangPreview;
            string m_slangError;
            frame_graph* m_frameGraph{};
            frame_graph_registry m_previewNodeRegistry;
            h32<frame_graph_subgraph> m_previewGraph{};
            compiled_preview_spirv m_previewSpirv;
            particle_emitter_runtime m_previewRuntime;
            dynamic_array<particle_emitter_data> m_previewEmitterData;
            orbit_preview_viewport m_previewViewport;
            f32 m_previewSpawnRate{50.f};
            u32 m_previewCapacityOverride{0};
            bool m_previewPlaying{true};
            bool m_showPreview{true};
            bool m_showSettings{true};
            bool m_showSlang{false};
            char m_newVarName[64]{};
            u32 m_newVarNameLen{0};
            u32 m_newVarTypeIdx{0};
            uuid m_renamingVarId{};
            char m_renameVarBuf[64]{};
            u32 m_renameVarLen{0};
            bool m_focusRenameVar{false};
        };

        class particle_editor final : public asset_editor
        {
        public:
            expected<> open(
                window_manager& wm, asset_registry& assetRegistry, window_handle parent, uuid assetId) override
            {
                m_window = wm.create_child_window<particle_graph_window>(parent, {}, {}, assetRegistry, assetId);

                if (!m_window)
                {
                    return "Failed to open particle graph editor"_err;
                }

                return no_error;
            }

            void close(window_manager& wm) override
            {
                wm.destroy_window(m_window);
                m_window = {};
            }

            expected<> save(window_manager& wm, asset_registry& assetRegistry) override
            {
                if (auto* const w = wm.try_access<particle_graph_window>(m_window))
                {
                    return w->save_asset(assetRegistry);
                }

                return "Particle graph editor window not found"_err;
            }

            window_handle get_window() const override
            {
                return m_window;
            }

        private:
            window_handle m_window{};
        };

        class particle_asset_editor_provider final : public asset_editor_provider
        {
            void fetch(deque<asset_editor_descriptor>& out) const override
            {
                out.push_back(asset_editor_descriptor{
                    .assetType = asset_type<particle_graph>,
                    .category = "Particles",
                    .name = "Particle Graph",
                    .createEditor = []() -> unique_ptr<asset_editor> { return allocate_unique<particle_editor>(); },
                });
            }
        };

        bool draw_particle_emitter_variables(const inspector_extension_context& ctx)
        {
            auto* const emitter = reinterpret_cast<particle_emitter_component*>(ctx.data);
            auto* const resReg = ctx.services.find<const resource_registry>();

            if (!emitter || !emitter->system || !resReg)
            {
                return false;
            }

            resource_ptr sysPtr = resReg->get_resource(emitter->system);
            if (!sysPtr)
            {
                return false;
            }

            sysPtr.load_start_async();
            if (!sysPtr.is_successfully_loaded() || sysPtr->variables.empty())
            {
                return false;
            }

            ui::context& uiCtx = ctx.ui;
            bool changed = false;

            ui::label(uiCtx, {}, "Variables"_hsv, {.textColor = uiCtx.get_theme().text});

            const auto findOverride = [&](const uuid& id) -> graph_input_override*
            {
                for (auto& ov : emitter->variables)
                {
                    if (ov.id == id)
                    {
                        return &ov;
                    }
                }
                return nullptr;
            };

            const auto removeOverride = [&](const uuid& id)
            {
                for (usize oi = 0; oi < emitter->variables.size(); ++oi)
                {
                    if (emitter->variables[oi].id == id)
                    {
                        emitter->variables.erase(emitter->variables.begin() + oi);
                        return;
                    }
                }
            };

            for (u32 vi = 0; vi < u32(sysPtr->variables.size()); ++vi)
            {
                const auto& var = sysPtr->variables[vi];
                uiCtx.push_id(vi);

                auto* existing = findOverride(var.id);
                graph_input_value val = existing ? existing->value : var.defaultValue;
                bool edited = false;

                {
                    auto row = ui::container_builder{}
                                   .direction(ui::layout_direction::left_to_right)
                                   .width(ui::percent_size(1.f))
                                   .gap(6.f)
                                   .align_y(ui::alignment_y::center)
                                   .build(uiCtx.get_layout());

                    ui::label(uiCtx,
                        {},
                        hashed_string_view{var.name.as<string_view>()},
                        {.textColor = existing ? uiCtx.get_theme().text : uiCtx.get_theme().textDisabled});

                    auto spacer = ui::container_builder{}.width(ui::fill_size()).build(uiCtx.get_layout());

                    if (existing)
                    {
                        const ui::layout_id rstId = uiCtx.make_id("pe_var_rst");
                        const bool hovRst = uiCtx.is_hovered(rstId);
                        {
                            auto rstBtn = ui::container_builder{}
                                              .id(rstId)
                                              .width(ui::fixed_size(20.f))
                                              .height(ui::fixed_size(20.f))
                                              .background_color(hovRst ? uiCtx.get_theme().frameBgHovered
                                                                       : ui::color{0.f, 0.f, 0.f, 0.f})
                                              .corner_radius(3.f)
                                              .align(ui::alignment::center())
                                              .build(uiCtx.get_layout());

                            ui::label(uiCtx,
                                {},
                                hashed_string_view{ICON_FA_ROTATE_LEFT},
                                {.textColor = hovRst ? uiCtx.get_theme().text : uiCtx.get_theme().textDisabled,
                                    .padding = {}});
                        }
                        if (uiCtx.was_clicked(rstId))
                        {
                            removeOverride(var.id);
                            changed = true;
                            uiCtx.pop_id();
                            continue;
                        }
                    }
                }

                switch (var.kind)
                {
                case node_primitive_kind::boolean: {
                    bool b = val.as_bool();
                    if (ui::checkbox(uiCtx, uiCtx.make_id("pe_var_b"), b, "Value"_hsv))
                    {
                        val = graph_input_value::from_bool(b);
                        edited = true;
                    }
                    break;
                }
                case node_primitive_kind::i32: {
                    i64 v = val.as_i32();
                    if (ui::drag_int(uiCtx,
                            uiCtx.make_id("pe_var_i"),
                            v,
                            1.f,
                            -1000000,
                            1000000,
                            ui::percent_size(1.f)))
                    {
                        val = graph_input_value::from_i32(i32(v));
                        edited = true;
                    }
                    break;
                }
                case node_primitive_kind::u32: {
                    i64 v = val.as_u32();
                    if (ui::drag_int(uiCtx, uiCtx.make_id("pe_var_u"), v, 1.f, 0, 1000000, ui::percent_size(1.f)))
                    {
                        val = graph_input_value::from_u32(u32(max<i64>(0, v)));
                        edited = true;
                    }
                    break;
                }
                case node_primitive_kind::f32:
                    if (ui::drag_float(uiCtx,
                            uiCtx.make_id("pe_var_f"),
                            val.data[0],
                            0.01f,
                            -10000.f,
                            10000.f,
                            ui::percent_size(1.f)))
                    {
                        edited = true;
                    }
                    break;
                case node_primitive_kind::vec2:
                    for (u32 c = 0; c < 2; ++c)
                    {
                        uiCtx.push_id(c);
                        edited |= ui::drag_float(uiCtx,
                            uiCtx.make_id("pe_var_v2"),
                            val.data[c],
                            0.01f,
                            -10000.f,
                            10000.f,
                            ui::percent_size(1.f));
                        uiCtx.pop_id();
                    }
                    break;
                case node_primitive_kind::vec3:
                    for (u32 c = 0; c < 3; ++c)
                    {
                        uiCtx.push_id(c);
                        edited |= ui::drag_float(uiCtx,
                            uiCtx.make_id("pe_var_v3"),
                            val.data[c],
                            0.01f,
                            -10000.f,
                            10000.f,
                            ui::percent_size(1.f));
                        uiCtx.pop_id();
                    }
                    break;
                case node_primitive_kind::vec4:
                    for (u32 c = 0; c < 4; ++c)
                    {
                        uiCtx.push_id(c);
                        const f32 minVal = var.hint == graph_input_hint::color ? 0.f : -10000.f;
                        const f32 maxVal = var.hint == graph_input_hint::color ? 1.f : 10000.f;
                        edited |= ui::drag_float(uiCtx,
                            uiCtx.make_id("pe_var_v4"),
                            val.data[c],
                            0.01f,
                            minVal,
                            maxVal,
                            ui::percent_size(1.f));
                        uiCtx.pop_id();
                    }
                    break;
                default:
                    break;
                }

                if (edited)
                {
                    if (existing)
                    {
                        existing->value = val;
                    }
                    else
                    {
                        emitter->variables.push_back({var.id, val});
                    }
                    changed = true;
                }

                uiCtx.pop_id();
            }

            return changed;
        }

        class particle_inspector_extension_provider final : public inspector_extension_provider
        {
            void fetch(deque<inspector_extension_descriptor>& out) const override
            {
                out.push_back(inspector_extension_descriptor{
                    .componentType = get_type_id<particle_emitter_component>(),
                    .draw = &draw_particle_emitter_variables,
                });
            }
        };
    }

    class particle_editor_module final : public module_interface
    {
    public:
        bool startup(const module_initializer& initializer) override
        {
            module_manager::get().load<vk::compiler_module>();
            particle_nodes::register_particle_nodes(m_particleRegistry);
            initializer.services->add<particle_graph_provider>().as<native_asset_provider>().unique(m_particleRegistry);
            initializer.services->add<particle_asset_editor_provider>().as<asset_editor_provider>().unique();
            initializer.services->add<particle_inspector_extension_provider>()
                .as<inspector_extension_provider>()
                .unique();
            return true;
        }

        void shutdown() override {}

        bool finalize() override
        {
            return true;
        }

    private:
        node_graph_registry m_particleRegistry;
    };
}

OBLO_MODULE_REGISTER(oblo::editor::particle_editor_module)
