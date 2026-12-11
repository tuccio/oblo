#include <oblo/editor/ui/artifact_picker.hpp>

#include <oblo/asset/asset_meta.hpp>
#include <oblo/asset/asset_registry.hpp>
#include <oblo/core/formatters/uuid_formatter.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/editor/data/drag_and_drop_payload.hpp>
#include <oblo/editor/services/asset_editor_manager.hpp>
#include <oblo/log/log.hpp>
#include <oblo/resource/resource_ptr.hpp>
#include <oblo/resource/resource_registry.hpp>
#include <oblo/ui/ui.hpp>

#include <IconsFontAwesome6.h>

#include <imgui.h>

namespace oblo::editor::ui
{
    namespace
    {
        void make_artifact_name(
            string_builder& builder, const uuid& id, artifact_meta& meta, const asset_registry& registry)
        {
            if (id.is_nil())
            {
                builder.append("None");
            }
            else if (registry.find_artifact_by_id(id, meta))
            {
                if (!registry.get_asset_name(meta.assetId, builder))
                {
                    OBLO_ASSERT(false);
                    builder.format("Unknown Asset");
                }

                builder.format("/{}", meta.name);
            }
            else
            {
                builder.format("{}", id);
            }
        }

        void make_artifact_name(string_builder& builder, const uuid& id, const resource_registry&)
        {
            if (id.is_nil())
            {
                builder.append("None");
            }
            else
            {
                builder.format("{}", id);
            }
        }
    }

    artifact_picker::artifact_picker(asset_registry& registry, asset_editor_manager* assetEditors) :
        m_assetRegistry{&registry}, m_assetEditors{assetEditors}
    {
    }

    artifact_picker::artifact_picker(const resource_registry& registry, asset_editor_manager* assetEditors) :
        m_resourceRegistry{&registry}, m_assetEditors{assetEditors}
    {
    }

    bool artifact_picker::draw(int uiId, const uuid& type, const uuid& ref)
    {
        m_currentRef = ref;

        ImGui::PushID(uiId);

        artifact_meta meta;

        string_builder builder;

        if (m_assetRegistry)
        {
            make_artifact_name(builder, m_currentRef, meta, *m_assetRegistry);
        }
        else
        {
            make_artifact_name(builder, m_currentRef, *m_resourceRegistry);
        }

        bool selectionChanged{};

        if (ImGui::BeginCombo("", builder.c_str()))
        {
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 8));

            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);

            if (ImGui::InputTextWithHint("##search",
                    "Filter ... " ICON_FA_MAGNIFYING_GLASS,
                    m_textFilter.InputBuf,
                    sizeof(m_textFilter.InputBuf)))
            {
                m_textFilter.Build();
            }

            if (m_assetRegistry)
            {
                m_assetRegistry->iterate_artifacts_by_type(type,
                    [this, &builder, &selectionChanged, &meta](const uuid&, const uuid& artifactId)
                    {
                        builder.clear();

                        make_artifact_name(builder, artifactId, meta, *m_assetRegistry);

                        if (!m_textFilter.PassFilter(builder.begin(), builder.end()))
                        {
                            return true;
                        }

                        if (ImGui::Selectable(builder.c_str()))
                        {
                            selectionChanged = true;
                            m_currentRef = artifactId;
                        }

                        return true;
                    });
            }

            ImGui::PopStyleVar();

            ImGui::EndCombo();
        }

        const bool hasInspect = m_assetEditors != nullptr && m_windowManager;

        if (hasInspect && ImGui::BeginPopupContextItem("##ctx"))
        {
            if (hasInspect && ImGui::MenuItem("Inspect"))
            {
                if (!m_assetEditors->open_resource(*m_windowManager, m_currentRef))
                {
                    log::error("Failed to open resource editor");
                }
            }

            ImGui::EndPopup();
        }

        if (m_assetRegistry && ImGui::BeginDragDropTarget())
        {
            if (auto* const artifactPayload = ImGui::AcceptDragDropPayload(payloads::Artifact))
            {
                const uuid id = payloads::unpack_artifact(artifactPayload->Data);

                artifact_meta dndMeta;

                if (m_assetRegistry->find_artifact_by_id(id, dndMeta) && meta.type == type)
                {
                    m_currentRef = id;
                    selectionChanged = true;
                }
            }
            else if (auto* const assetPayload = ImGui::AcceptDragDropPayload(payloads::Asset))
            {
                const uuid id = payloads::unpack_asset(assetPayload->Data);

                // Iterate all artifacts for this asset, we just take the first that matches the type
                dynamic_array<uuid> artifacts;

                if (m_assetRegistry->find_asset_artifacts(id, artifacts))
                {
                    artifact_meta artifactMeta;

                    for (const uuid& artifactId : artifacts)
                    {
                        if (m_assetRegistry->find_artifact_by_id(artifactId, artifactMeta) && artifactMeta.type == type)
                        {
                            m_currentRef = artifactMeta.artifactId;
                            selectionChanged = true;
                            break;
                        }
                    }
                }
            }

            ImGui::EndDragDropTarget();
        }

        ImGui::PopID();

        return selectionChanged;
    }

    uuid artifact_picker::get_current_ref() const
    {
        return m_currentRef;
    }

    void artifact_picker::set_window_manager(window_manager* wm)
    {
        m_windowManager = wm;
    }

    bool artifact_picker::draw(::oblo::ui::context& ctx, int uiId, const uuid& type, const uuid& ref)
    {
        namespace u = ::oblo::ui;
        m_currentRef = ref;

        ctx.push_id(u32(uiId));
        artifact_meta meta;
        string_builder builder;

        if (m_assetRegistry)
        {
            make_artifact_name(builder, m_currentRef, meta, *m_assetRegistry);
        }
        else if (m_resourceRegistry)
        {
            make_artifact_name(builder, m_currentRef, *m_resourceRegistry);
        }

        const u::layout_id btnId = ctx.make_id("picker_btn");
        const u::layout_id popupId = ctx.make_id("picker_popup");

        if (u::button(ctx, btnId, builder.as<hashed_string_view>()))
        {
            u::open_popup(ctx, popupId);
        }

        bool selectionChanged = false;
        u::rect btnRect{};
        vec2 popupPos{};
        if (ctx.get_last_frame_rect(btnId, btnRect))
        {
            popupPos = {btnRect.x, btnRect.y + btnRect.height + 2.f};
        }

        if (u::begin_popup(ctx, popupId, popupPos))
        {
            auto scroll = u::scroll_area(ctx,
                ctx.make_id("picker_scroll"),
                {.width = u::fixed_size(240.f), .height = u::fixed_size(200.f)});

            if (u::selectable(ctx, ctx.make_id("none"), "None"_hsv, m_currentRef.is_nil()))
            {
                m_currentRef = {};
                selectionChanged = true;
                u::close_popup(ctx, popupId);
            }

            if (m_assetRegistry)
            {
                u32 idx = 0;
                m_assetRegistry->iterate_artifacts_by_type(type,
                    [&](const uuid&, const uuid& artifactId)
                    {
                        ++idx;
                        builder.clear();
                        make_artifact_name(builder, artifactId, meta, *m_assetRegistry);

                        if (u::selectable(ctx, ctx.make_id(idx), builder.as<hashed_string_view>(), artifactId == m_currentRef))
                        {
                            m_currentRef = artifactId;
                            selectionChanged = true;
                            u::close_popup(ctx, popupId);
                        }

                        return true;
                    });
            }

            u::end_popup(ctx);
        }

        ctx.pop_id();
        return selectionChanged;
    }
}