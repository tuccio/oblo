#include <oblo/editor/windows/metrics_window.hpp>

#include <oblo/core/platform/core.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/editor/service_context.hpp>
#include <oblo/editor/ui/oblo_ui_host.hpp>
#include <oblo/editor/ui/property_table.hpp>
#include <oblo/editor/utility/data_inspector.hpp>
#include <oblo/editor/window_update_context.hpp>
#include <oblo/editor/windows/memory_usage_metrics.hpp>
#include <oblo/metrics/async_metrics.hpp>
#include <oblo/metrics/metrics_module.hpp>
#include <oblo/modules/module_manager.hpp>
#include <oblo/properties/property_registry.hpp>
#include <oblo/renderer/draw/resource_cache.hpp>
#include <oblo/renderer/graph/frame_graph.hpp>
#include <oblo/renderer/renderer.hpp>

#include <imgui.h>

namespace oblo::editor
{
    namespace
    {
        enum class metrics_state : u8
        {
            idle,
            pending,
            downloading,
        };

        struct metrics_entry
        {
            type_id type;
            buffered_array<byte, 256> data;
        };

        struct displayed_metric
        {
            metrics_entry entry;
            property_tree tree;
        };
    }

    struct metrics_window::impl
    {
        metrics_module* metricsModule{};
        const property_registry* propertyRegistry{};
        const resource_cache* resourceCache{};
        frame_graph* frameGraph{};
        oblo_ui_host uiHost;
        metrics_state state = metrics_state::idle;
        dynamic_array<async_metrics> collectedMetrics;
        dynamic_array<async_metrics::entry> globalMetrics;
        dynamic_array<displayed_metric> displayedMetrics;
        data_inspector inspector;
        bool keepRecording{true};

        void draw()
        {
            if (!frameGraph || !uiHost.begin_frame(ImGui::GetIO().DeltaTime))
            {
                return;
            }

            namespace u = ::oblo::ui;
            u::context& ctx = uiHost.ui();

            {
                auto root = u::panel(ctx,
                    ctx.make_id("metrics_root"),
                    {
                        .backgroundColor = ctx.get_theme().windowBg,
                        .cornerRadius = 0.f,
                        .padding = {8.f, 8.f, 8.f, 8.f},
                        .direction = u::layout_direction::top_to_bottom,
                        .gap = 8.f,
                        .width = u::percent_size(1.f),
                        .height = u::percent_size(1.f),
                    });

                {
                    auto bar = u::panel(ctx,
                        ctx.make_id("toolbar"),
                        {
                            .backgroundColor = ctx.get_theme().panelBg,
                            .padding = {6.f, 6.f, 4.f, 4.f},
                            .direction = u::layout_direction::left_to_right,
                            .gap = 10.f,
                            .width = u::percent_size(1.f),
                            .height = u::fit_size(),
                            .alignment = u::alignment::center_left(),
                        });

                    if (state == metrics_state::idle)
                    {
                        if (u::button(ctx, ctx.make_id("rec"), "Record Metrics"_hsv))
                        {
                            request_metrics();
                        }
                    }
                    else
                    {
                        if (u::button(ctx, ctx.make_id("cancel"), "Cancel"_hsv))
                        {
                            metricsModule->stop_collecting();
                            state = metrics_state::idle;
                        }
                    }

                    u::checkbox(ctx, ctx.make_id("cont"), keepRecording, "Continuous recording"_hsv);
                }

                auto scroll = u::scroll_area(ctx,
                    ctx.make_id("metrics_scroll"),
                    {.width = u::percent_size(1.f), .height = u::percent_size(1.f)});

                ui::property_table::set_ui_context(&ctx);
                inspector.begin();
                string_builder builder;

                u32 idx = 0;
                for (auto& metricEntry : displayedMetrics)
                {
                    ctx.push_id(++idx);
                    builder = metricEntry.entry.type.name;

                    const u::layout_id hdrId = ctx.make_id("hdr");
                    ctx.set_tree_open(hdrId, true);
                    if (u::collapsing_header(ctx, hdrId, builder.as<hashed_string_view>(), true))
                    {
                        ctx.begin_disabled();
                        inspector.build_property_table(metricEntry.tree, metricEntry.entry.data.data());
                        ctx.end_disabled();
                    }
                    ctx.pop_id();
                }

                inspector.end();
                ui::property_table::set_ui_context(nullptr);
            }

            uiHost.end_frame(*frameGraph);
        }

        void update_state()
        {
            if (state != metrics_state::idle)
            {
                if (state == metrics_state::pending)
                {
                    collectedMetrics.clear();

                    metricsModule->stop_collecting();
                    metricsModule->collect_metrics(collectedMetrics);

                    state = metrics_state::downloading;
                }

                if (state == metrics_state::downloading)
                {
                    bool allDone = true;

                    for (auto& m : collectedMetrics)
                    {
                        if (!m.is_done())
                        {
                            m.update();
                            allDone = false;
                        }
                    }

                    if (allDone)
                    {

                        displayedMetrics.clear();

                        gather_global_metrics();

                        push_displayed_metrics(globalMetrics);

                        for (auto& m : collectedMetrics)
                        {
                            push_displayed_metrics(m.get_entries());
                        }

                        collectedMetrics.clear();
                        state = metrics_state::idle;

                        if (keepRecording)
                        {
                            request_metrics();
                        }
                    }
                }
            }
        }

        void request_metrics()
        {
            state = metrics_state::pending;
            metricsModule->start_collecting();
        }

        void gather_global_metrics()
        {
            globalMetrics.clear();

            memory_usage_metrics memoryUsage{
                .ram = platform::get_ram_usage().value_or(0),

            };

            if (resourceCache)
            {
                memoryUsage.vramTextureResources = resourceCache->calculate_texture_usage();
            }

            set_metrics_data_sync<memory_usage_metrics>(globalMetrics.emplace_back(), memoryUsage);
        }

        void push_displayed_metrics(span<const async_metrics_entry> entries)
        {
            for (const auto& entry : entries)
            {
                const expected e = entry.download.try_get_result();

                if (e.has_value())
                {
                    auto& newEntry = displayedMetrics.emplace_back();

                    newEntry.entry.type = entry.type;
                    newEntry.entry.data = std::move(e.value());

                    propertyRegistry->try_build_from_reflection(newEntry.tree, entry.type);
                }
            }
        }
    };

    metrics_window::metrics_window() = default;
    metrics_window::~metrics_window()
    {
        if (m_impl && m_impl->frameGraph)
        {
            m_impl->uiHost.shutdown(*m_impl->frameGraph);
        }
    }

    bool metrics_window::init(const window_update_context& ctx)
    {
        m_impl = allocate_unique<impl>();
        m_impl->metricsModule = module_manager::get().find<metrics_module>();
        m_impl->propertyRegistry = ctx.services.find<const property_registry>();
        auto* const reflection = ctx.services.find<const reflection::reflection_registry>();

        if (!reflection || !m_impl->metricsModule || !m_impl->propertyRegistry)
        {
            return false;
        }

        m_impl->inspector.init(reflection, nullptr);

        auto* const r = ctx.services.find<renderer>();

        if (r)
        {
            m_impl->resourceCache = &r->get_resource_cache();
        }

        m_impl->frameGraph = ctx.services.find<frame_graph>();
        if (m_impl->frameGraph)
        {
            m_impl->uiHost.init(*m_impl->frameGraph);
        }

        return true;
    }

    bool metrics_window::update(const window_update_context&)
    {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{});
        bool isOpen = true;

        if (ImGui::Begin("Metrics Monitor", &isOpen, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse))
        {
            m_impl->update_state();
            m_impl->draw();
        }

        ImGui::End();
        ImGui::PopStyleVar();
        return isOpen;
    }
}