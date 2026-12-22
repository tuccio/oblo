#include <oblo/editor/windows/frame_capture_window.hpp>

#include <oblo/core/dynamic_array.hpp>
#include <oblo/core/filesystem/filesystem.hpp>
#include <oblo/core/platform/core.hpp>
#include <oblo/core/string/string.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/editor/service_context.hpp>
#include <oblo/editor/ui/constants.hpp>
#include <oblo/editor/ui/property_table.hpp>
#include <oblo/editor/ui/ui_shell.hpp>
#include <oblo/editor/utility/data_inspector.hpp>
#include <oblo/editor/window_update_context.hpp>
#include <oblo/editor/windows/memory_usage_metrics.hpp>
#include <oblo/gpu/gpu_instance.hpp>
#include <oblo/gpu/structs.hpp>
#include <oblo/log/log.hpp>
#include <oblo/metrics/async_metrics.hpp>
#include <oblo/metrics/metrics_module.hpp>
#include <oblo/modules/module_manager.hpp>
#include <oblo/properties/property_registry.hpp>
#include <oblo/properties/property_value_wrapper.hpp>
#include <oblo/properties/serialization/data_document.hpp>
#include <oblo/properties/serialization/json.hpp>
#include <oblo/renderer/draw/resource_cache.hpp>
#include <oblo/renderer/renderer.hpp>

#include <algorithm>
#include <chrono>

namespace oblo::editor
{
    namespace
    {
        enum class active_tab : u8
        {
            profiling,
            metrics,
        };

        struct captured_executable_stats
        {
            string label;
            dynamic_array<gpu::pipeline_executable_info> executables;
        };

        struct captured_metric_entry
        {
            type_id type;
            buffered_array<byte, 256> data;
            property_tree tree;
        };

        void format_stat_value(string_builder& sb, const gpu::pipeline_executable_statistic& stat)
        {
            switch (stat.format)
            {
            case gpu::pipeline_executable_statistic_format::bool32:
                sb.format("{}", stat.value.b32 ? "true" : "false");
                break;
            case gpu::pipeline_executable_statistic_format::i64:
                sb.format("{}", stat.value.i64);
                break;
            case gpu::pipeline_executable_statistic_format::u64:
                sb.format("{}", stat.value.u64);
                break;
            case gpu::pipeline_executable_statistic_format::f64:
                sb.format("{:.3f}", stat.value.f64);
                break;
            }
        }

        void append_csv_escaped(string_builder& sb, string_view s)
        {
            bool needsQuotes = false;
            for (const char c : s)
            {
                if (c == ',' || c == '"' || c == '\n' || c == '\r')
                {
                    needsQuotes = true;
                    break;
                }
            }

            if (!needsQuotes)
            {
                sb.append(s);
                return;
            }

            sb.append('"');
            for (const char c : s)
            {
                if (c == '"')
                {
                    sb.append("\"\"");
                }
                else
                {
                    sb.append(c);
                }
            }
            sb.append('"');
        }

        void write_stat_value(
            data_document& doc, u32 parent, hashed_string_view key, const gpu::pipeline_executable_statistic& stat)
        {
            switch (stat.format)
            {
            case gpu::pipeline_executable_statistic_format::bool32:
                doc.child_value(parent, key, property_value_wrapper{stat.value.b32});
                break;
            case gpu::pipeline_executable_statistic_format::i64:
                doc.child_value(parent, key, property_value_wrapper{stat.value.i64});
                break;
            case gpu::pipeline_executable_statistic_format::u64:
                doc.child_value(parent, key, property_value_wrapper{stat.value.u64});
                break;
            case gpu::pipeline_executable_statistic_format::f64:
                doc.child_value(parent, key, property_value_wrapper{stat.value.f64});
                break;
            }
        }
    }

    struct profiler_window::impl
    {
        oblo::renderer* renderer{};
        gpu::gpu_instance* gpu{};
        metrics_module* metricsModule{};
        const property_registry* propertyRegistry{};
        const resource_cache* resourceCache{};
        ui_shell* shell{};
        data_inspector inspector;

        bool awaitingCapture{false};
        bool metricsDownloading{false};
        bool keepRecording{false};
        active_tab currentTab{active_tab::profiling};
        dynamic_array<async_metrics> pendingMetrics;

        f64 totalDurationMs{0.0};
        u32 deviceSubgroupSize{0};
        string lastExportPath;
        dynamic_array<gpu::gpu_pass_timing> passTimings;
        dynamic_array<captured_executable_stats> pipelineStats;
        dynamic_array<captured_metric_entry> capturedMetrics;

        const captured_executable_stats* find_stats(string_view label) const
        {
            for (const auto& entry : pipelineStats)
            {
                if (entry.label == label)
                {
                    return &entry;
                }
            }

            return nullptr;
        }

        void request_capture()
        {
            if (!gpu)
            {
                return;
            }

            gpu->request_frame_capture();
            awaitingCapture = true;

            if (metricsModule)
            {
                pendingMetrics.clear();
                metricsModule->stop_collecting();
                metricsModule->start_collecting();
            }
        }

        void collect_pipeline_stats()
        {
            pipelineStats.clear();
            if (!renderer)
            {
                return;
            }

            renderer->collect_pipeline_executable_stats(
                [this](cstring_view label, span<const gpu::pipeline_executable_info> executables)
                {
                    auto& dst = pipelineStats.emplace_back();
                    dst.label = label;
                    dst.executables.reserve(executables.size());
                    for (const auto& e : executables)
                    {
                        dst.executables.push_back(e);
                    }
                });
        }

        void update_state()
        {
            if (awaitingCapture && gpu)
            {
                const auto state = gpu->get_frame_capture_state();
                if (state == gpu::frame_capture_state::ready)
                {
                    if (gpu->read_frame_capture(passTimings))
                    {
                        totalDurationMs = 0.0;
                        for (const auto& t : passTimings)
                        {
                            totalDurationMs += t.durationMs;
                        }

                        std::sort(passTimings.begin(),
                            passTimings.end(),
                            [](const gpu::gpu_pass_timing& a, const gpu::gpu_pass_timing& b)
                            { return a.durationMs > b.durationMs; });

                        deviceSubgroupSize = gpu->get_device_info().subgroupSize;
                        collect_pipeline_stats();
                    }

                    awaitingCapture = false;

                    if (metricsModule)
                    {
                        pendingMetrics.clear();
                        metricsModule->stop_collecting();
                        metricsModule->collect_metrics(pendingMetrics);
                        metricsDownloading = !pendingMetrics.empty();
                    }
                }
            }

            if (metricsDownloading)
            {
                bool allDone = true;
                for (auto& m : pendingMetrics)
                {
                    if (!m.is_done())
                    {
                        m.update();
                        allDone = false;
                    }
                }

                if (allDone)
                {
                    capturedMetrics.clear();

                    {
                        memory_usage_metrics memoryUsage{
                            .ram = platform::get_ram_usage().value_or(0),
                        };

                        if (resourceCache)
                        {
                            memoryUsage.vramTextureResources = resourceCache->calculate_texture_usage();
                        }

                        async_metrics_entry globalEntry;
                        set_metrics_data_sync<memory_usage_metrics>(globalEntry, memoryUsage);
                        if (const expected e = globalEntry.download.try_get_result(); e.has_value())
                        {
                            auto& dst = capturedMetrics.emplace_back();
                            dst.type = globalEntry.type;
                            dst.data = std::move(e.value());
                            if (propertyRegistry)
                            {
                                propertyRegistry->try_build_from_reflection(dst.tree, globalEntry.type);
                            }
                        }
                    }

                    for (auto& m : pendingMetrics)
                    {
                        for (const auto& entry : m.get_entries())
                        {
                            const expected e = entry.download.try_get_result();
                            if (e.has_value())
                            {
                                auto& dst = capturedMetrics.emplace_back();
                                dst.type = entry.type;
                                dst.data = std::move(e.value());
                                if (propertyRegistry)
                                {
                                    propertyRegistry->try_build_from_reflection(dst.tree, entry.type);
                                }
                            }
                        }
                    }

                    pendingMetrics.clear();
                    metricsDownloading = false;

                    if (keepRecording && !awaitingCapture)
                    {
                        request_capture();
                    }
                }
            }
            else if (keepRecording && !awaitingCapture)
            {
                request_capture();
            }
        }

        string build_csv() const
        {
            string_builder sb;
            sb.append("pass,duration_ms,percent,subgroup_size,executable,statistic,value\n");

            for (const auto& p : passTimings)
            {
                const f64 pct = totalDurationMs > 0.0 ? (p.durationMs / totalDurationMs) * 100.0 : 0.0;
                const auto* stats = find_stats(p.label);

                if (stats && !stats->executables.empty())
                {
                    for (const auto& exec : stats->executables)
                    {
                        if (exec.statistics.empty())
                        {
                            append_csv_escaped(sb, p.label);
                            sb.format(",{:.4f},{:.2f},{},", p.durationMs, pct, exec.subgroupSize);
                            append_csv_escaped(sb, exec.name);
                            sb.append(",,\n");
                            continue;
                        }

                        for (const auto& stat : exec.statistics)
                        {
                            append_csv_escaped(sb, p.label);
                            sb.format(",{:.4f},{:.2f},{},", p.durationMs, pct, exec.subgroupSize);
                            append_csv_escaped(sb, exec.name);
                            sb.append(',');
                            append_csv_escaped(sb, stat.name);
                            sb.append(',');
                            format_stat_value(sb, stat);
                            sb.append('\n');
                        }
                    }
                }
                else if (p.perfCounters.empty())
                {
                    append_csv_escaped(sb, p.label);
                    sb.format(",{:.4f},{:.2f},,,,\n", p.durationMs, pct);
                }

                for (const auto& counter : p.perfCounters)
                {
                    append_csv_escaped(sb, p.label);
                    sb.format(",{:.4f},{:.2f},,perf_counter,", p.durationMs, pct);
                    append_csv_escaped(sb, counter.name);
                    sb.format(",{:.3f}\n", counter.value);
                }
            }

            return string{sb.view()};
        }

        data_document build_export_document() const
        {
            data_document doc;
            doc.init();

            const u32 root = doc.get_root();
            doc.make_object(root);

            doc.child_value(root, "deviceSubgroupSize"_hsv, property_value_wrapper{deviceSubgroupSize});
            doc.child_value(root, "totalDurationMs"_hsv, property_value_wrapper{totalDurationMs});

            const u32 passesNode = doc.child_array(root, "passes"_hsv);

            for (const auto& p : passTimings)
            {
                const f64 pct = totalDurationMs > 0.0 ? (p.durationMs / totalDurationMs) * 100.0 : 0.0;

                const u32 passNode = doc.array_push_back(passesNode);
                doc.make_object(passNode);

                doc.child_value(passNode, "label"_hsv, property_value_wrapper{string_view{p.label}});
                doc.child_value(passNode, "durationMs"_hsv, property_value_wrapper{p.durationMs});
                doc.child_value(passNode, "percent"_hsv, property_value_wrapper{pct});

                const u32 execsNode = doc.child_array(passNode, "executables"_hsv);

                if (const auto* stats = find_stats(p.label))
                {
                    for (const auto& exec : stats->executables)
                    {
                        const u32 execNode = doc.array_push_back(execsNode);
                        doc.make_object(execNode);

                        doc.child_value(execNode, "name"_hsv, property_value_wrapper{string_view{exec.name}});
                        doc.child_value(execNode, "subgroupSize"_hsv, property_value_wrapper{exec.subgroupSize});

                        const u32 statsNode = doc.child_object(execNode, "statistics"_hsv);
                        for (const auto& stat : exec.statistics)
                        {
                            write_stat_value(doc, statsNode, hashed_string_view{stat.name}, stat);
                        }
                    }
                }

                if (!p.perfCounters.empty())
                {
                    const u32 perfNode = doc.child_object(passNode, "perfCounters"_hsv);
                    for (const auto& counter : p.perfCounters)
                    {
                        doc.child_value(perfNode,
                            hashed_string_view{counter.name},
                            property_value_wrapper{counter.value});
                    }
                }
            }

            return doc;
        }

        void export_json()
        {
            const auto now = std::chrono::system_clock::now().time_since_epoch();
            const auto secs = std::chrono::duration_cast<std::chrono::seconds>(now).count();

            const auto dirRes = filesystem::create_directories("captures");
            (void) dirRes;

            string_builder pathBuilder;
            pathBuilder.format("captures/profile_{}.json", secs);
            lastExportPath = string{pathBuilder.view()};

            const data_document doc = build_export_document();
            if (const auto r = json::write(doc, lastExportPath.c_str()); !r)
            {
                log::error("Failed to write frame capture to {}", lastExportPath);
                return;
            }

            log::info("Exported frame capture to {}", lastExportPath);
        }

        void draw()
        {
            if (!shell)
            {
                return;
            }

            ui::context& ctx = shell->ui();

            auto root = ui::panel(ctx,
                ctx.make_id("profiler_root"),
                {
                    .backgroundColor = ctx.get_theme().panelBg,
                    .cornerRadius = 0.f,
                    .padding = {8.f, 8.f, 8.f, 8.f},
                    .direction = ui::layout_direction::top_to_bottom,
                    .gap = 8.f,
                    .width = ui::percent_size(1.f),
                    .height = ui::percent_size(1.f),
                });

            {
                auto bar = ui::panel(ctx,
                    ctx.make_id("toolbar"),
                    {
                        .backgroundColor = ctx.get_theme().panelBg,
                        .padding = {6.f, 6.f, 4.f, 4.f},
                        .direction = ui::layout_direction::left_to_right,
                        .gap = 10.f,
                        .width = ui::percent_size(1.f),
                        .height = ui::fit_size(),
                        .alignment = ui::alignment::center_left(),
                    });

                constexpr ui::button_style captureButtonStyle = {.width = ui::fixed_size(120.f)};

                if (awaitingCapture || keepRecording)
                {
                    ctx.begin_disabled();
                    ui::button(ctx, ctx.make_id("capturing"), "Capturing..."_hsv, captureButtonStyle);
                    ctx.end_disabled();
                }
                else
                {
                    if (ui::button(ctx, ctx.make_id("capture"), "Capture Frame"_hsv, captureButtonStyle))
                    {
                        request_capture();
                    }
                }

                ui::checkbox(ctx, ctx.make_id("cont"), keepRecording, "Continuous"_hsv);

                const bool noPassTimings = passTimings.empty();

                if (noPassTimings)
                {
                    ctx.begin_disabled();
                }

                if (ui::button(ctx, ctx.make_id("copy_csv"), "Copy CSV"_hsv))
                {
                    const string csv = build_csv();
                    ctx.set_clipboard_text(csv.c_str());
                    log::info("Copied GPU profile CSV to clipboard");
                }

                if (ui::button(ctx, ctx.make_id("export_json"), "Export JSON"_hsv))
                {
                    export_json();
                }

                if (noPassTimings)
                {
                    ctx.end_disabled();
                }

                string_builder status;

                if (!passTimings.empty())
                {
                    status.format("Total: {:.3f} ms ({} passes)", totalDurationMs, passTimings.size());
                }
                else if (awaitingCapture)
                {
                    status.append("Capturing next frame...");
                }
                else
                {
                    status.append("Idle");
                }

                ui::label(ctx,
                    ctx.make_id("status"),
                    status.as<hashed_string_view>(),
                    {.textColor = ctx.get_theme().textDisabled});
            }

            if (gpu && !gpu->has_pipeline_executables_info())
            {
                ui::label(ctx,
                    ctx.make_id("ext_warn"),
                    "Pipeline executables info is disabled or not supported",
                    {.textColor = colors::yellow});
            }

            {
                auto tabs = ui::panel(ctx,
                    ctx.make_id("tabs"),
                    {
                        .backgroundColor = ctx.get_theme().panelBg,
                        .padding = {4.f, 4.f, 2.f, 2.f},
                        .direction = ui::layout_direction::left_to_right,
                        .gap = 8.f,
                        .width = ui::percent_size(1.f),
                        .height = ui::fit_size(),
                        .alignment = ui::alignment::center_left(),
                    });

                const ui::button_style activeTabStyle{
                    .idleColor = ctx.get_theme().accent,
                    .hoverColor = ctx.get_theme().accent,
                    .activeColor = ctx.get_theme().accent,
                };

                if (ui::button(ctx,
                        ctx.make_id("tab_prof"),
                        "Profiling"_hsv,
                        currentTab == active_tab::profiling ? activeTabStyle : ui::button_style{}))
                {
                    currentTab = active_tab::profiling;
                }

                if (ui::button(ctx,
                        ctx.make_id("tab_metrics"),
                        "Metrics"_hsv,
                        currentTab == active_tab::metrics ? activeTabStyle : ui::button_style{}))
                {
                    currentTab = active_tab::metrics;
                }
            }

            auto scroll = ui::scroll_area(ctx,
                ctx.make_id("profiler_scroll"),
                {.width = ui::percent_size(1.f), .height = ui::fill_size()});

            string_builder sb;

            if (currentTab == active_tab::profiling)
            {
                if (passTimings.empty())
                {
                    ui::label(ctx, ctx.make_id("no_capture"), "Click Capture Frame to record GPU pass timings.");
                }

                u32 idx = 0;

                for (const auto& pass : passTimings)
                {
                    ctx.push_id(++idx);
                    const f64 pct = totalDurationMs > 0.0 ? (pass.durationMs / totalDurationMs) * 100.0 : 0.0;

                    sb.clear();
                    sb.format("{}  —  {:.3f} ms ({:.1f}%)", pass.label, pass.durationMs, pct);

                    if (ui::collapsing_header(ctx, ctx.make_id("pass_hdr"), sb.as<hashed_string_view>(), false))
                    {
                        if (const auto* stats = find_stats(pass.label); stats && !stats->executables.empty())
                        {
                            u32 execIdx = 0;
                            for (const auto& exec : stats->executables)
                            {
                                ctx.push_id(++execIdx);
                                sb.clear();
                                sb.format("{} (subgroup={})", exec.name, exec.subgroupSize);
                                ui::label(ctx, ctx.make_id("exec_name"), sb.as<hashed_string_view>());

                                for (u32 s = 0; s < exec.statistics.size(); ++s)
                                {
                                    ctx.push_id(s);
                                    sb.clear();
                                    sb.format("  {}: ", exec.statistics[s].name);
                                    format_stat_value(sb, exec.statistics[s]);
                                    ui::label(ctx, ctx.make_id("stat_line"), sb.as<hashed_string_view>());
                                    ctx.pop_id();
                                }

                                ctx.pop_id();
                            }
                        }
                        else if (pass.perfCounters.empty())
                        {
                            ui::label(ctx, ctx.make_id("no_stats"), "  No pipeline executable statistics available");
                        }

                        if (!pass.perfCounters.empty())
                        {
                            ui::label(ctx, ctx.make_id("perf_hdr"_hsv), "Hardware Counters");
                            const ui::id_scope perfCounters{ctx, "perf_counters"_hsv};

                            for (u32 c = 0; c < pass.perfCounters.size(); ++c)
                            {
                                const auto& counter = pass.perfCounters[c];
                                ctx.push_id(c);
                                sb.clear();
                                if (!counter.unit.empty())
                                {
                                    sb.format("  {}: {:.3f} {}", counter.name, counter.value, counter.unit);
                                }
                                else
                                {
                                    sb.format("  {}: {:.3f}", counter.name, counter.value);
                                }
                                ui::label(ctx, ctx.make_id("perf_line"), sb.as<hashed_string_view>());
                                ctx.pop_id();
                            }
                        }
                    }

                    ctx.pop_id();
                }
            }
            else
            {
                if (capturedMetrics.empty())
                {
                    ui::label(ctx,
                        ctx.make_id("no_metrics"),
                        metricsDownloading ? "Downloading metrics..." : "No metrics captured yet.");
                }
                else
                {
                    property_table::set_ui_context(&ctx);
                    inspector.begin();

                    u32 mIdx = 0;
                    for (auto& metric : capturedMetrics)
                    {
                        ctx.push_id(10000u + (++mIdx));
                        sb.clear();
                        sb = metric.type.name;

                        if (ui::collapsing_header(ctx, ctx.make_id("m_hdr"), sb.as<hashed_string_view>(), true))
                        {
                            ctx.begin_disabled();
                            inspector.build_property_table(metric.tree, metric.data.data());
                            ctx.end_disabled();
                        }

                        ctx.pop_id();
                    }

                    inspector.end();
                    property_table::set_ui_context(nullptr);
                }
            }
        }
    };

    profiler_window::profiler_window() = default;
    profiler_window::~profiler_window() = default;

    bool profiler_window::init(const window_update_context& ctx)
    {
        m_impl = allocate_unique<impl>();
        m_impl->renderer = ctx.services.find<oblo::renderer>();
        if (m_impl->renderer)
        {
            m_impl->gpu = &m_impl->renderer->get_gpu_instance();
            m_impl->resourceCache = &m_impl->renderer->get_resource_cache();
        }

        m_impl->metricsModule = module_manager::get().find<metrics_module>();
        m_impl->propertyRegistry = ctx.services.find<const property_registry>();

        if (auto* const reflection = ctx.services.find<const reflection::reflection_registry>())
        {
            m_impl->inspector.init(reflection, nullptr);
        }

        m_impl->shell = ctx.services.find<ui_shell>();
        return m_impl->gpu != nullptr;
    }

    bool profiler_window::update(const window_update_context&)
    {
        bool isOpen = true;

        if (!m_impl->shell)
        {
            return isOpen;
        }

        if (m_impl->shell->begin_panel("frame_capture"_hsv, "Frame Capture", &isOpen, ui::dock_zone::none))
        {
            m_impl->update_state();
            m_impl->draw();
            m_impl->shell->end_panel();
        }

        if (!isOpen)
        {
            m_impl->shell->remove_panel("frame_capture"_hsv);
        }

        return isOpen;
    }
}
