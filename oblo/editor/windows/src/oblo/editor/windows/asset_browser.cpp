#include <oblo/editor/windows/asset_browser.hpp>

#include <oblo/asset/asset_meta.hpp>
#include <oblo/asset/asset_path.hpp>
#include <oblo/asset/asset_registry.hpp>
#include <oblo/asset/descriptors/native_asset_descriptor.hpp>
#include <oblo/core/array_size.hpp>
#include <oblo/core/debug.hpp>
#include <oblo/core/deque.hpp>
#include <oblo/core/dynamic_array.hpp>
#include <oblo/core/filesystem/directory_watcher.hpp>
#include <oblo/core/filesystem/filesystem.hpp>
#include <oblo/core/formatters/uuid_formatter.hpp>
#include <oblo/core/platform/shell.hpp>
#include <oblo/core/service_registry.hpp>
#include <oblo/core/string/string.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/core/time/clock.hpp>
#include <oblo/core/unordered_map.hpp>
#include <oblo/core/uuid.hpp>
#include <oblo/editor/data/drag_and_drop_payload.hpp>
#include <oblo/editor/providers/asset_editor_provider.hpp>
#include <oblo/editor/service_context.hpp>
#include <oblo/editor/services/asset_editor_manager.hpp>
#include <oblo/editor/ui/oblo_ui_host.hpp>
#include <oblo/editor/window_manager.hpp>
#include <oblo/editor/window_update_context.hpp>
#include <oblo/log/log.hpp>
#include <oblo/modules/module_manager.hpp>
#include <oblo/properties/serialization/data_document.hpp>
#include <oblo/renderer/graph/frame_graph.hpp>

#include <imgui.h>
#include <imgui_internal.h>

#include <IconsFontAwesome6.h>

#include <filesystem>

namespace oblo::editor
{
    namespace
    {
        enum class asset_browser_entry_kind : u8
        {
            directory,
            asset,
        };

        struct asset_browser_entry
        {
            asset_browser_entry_kind kind;
            asset_meta meta;
            deque<artifact_meta> artifacts;
            string_builder assetPath;
            string_builder name;
            u32 assetColorIdx{};
        };

        struct directory_tree_entry
        {
            string_builder assetPath;
            u32 firstChild{};
            u32 lastChild{};
        };

        struct asset_browser_directory
        {
            deque<asset_browser_entry> entries;
            bool isRoot;
        };

        struct create_menu_item
        {
            cstring_view name;
            uuid assetTypeId{};
        };

        struct rename_context
        {
            char buffer[255];

            bool isAppearing;

            const asset_browser_entry* activeRenameEntry;

            bool is_renaming() const;
            bool is_renaming(const asset_browser_entry* other) const;
            void start_renaming(const asset_registry& registry, const asset_browser_entry* other);
            void stop_renaming(const asset_registry& registry, bool apply);

            void init(string_view str)
            {
                constexpr auto maxLen = array_size(rename_context{}.buffer) - 1;
                const auto len = min<usize>(str.size(), maxLen);

                std::memcpy(buffer, str.data(), len);
                buffer[len] = '\0';

                isAppearing = true;
            }
        };

        constexpr f32 g_BigIconsFontSize = 48.f;

        constexpr u32 g_Transparent = 0x00000000;
        constexpr u32 g_DirectoryColor = 0xFF7CC9E6;
        constexpr u32 g_FileColor = 0xFFDCEEEE;

        constexpr u32 g_Colors[] = {
            0xFF82DC59,
            0xFFF87574,
            0xFF58B5E1,
            0xFF2CC0A1,
            0xFFF4BB8F,
            0xFFEBC30E,
            0xFFBF83F8,
            0xFFF79302,
        };

        constexpr hashed_string_view g_PayloadAsset = "oblo::asset"_hsv;
        constexpr hashed_string_view g_PayloadAssetDir = "oblo::assetdir"_hsv;

        bool big_icon_widget(ImU32 iconColor,
            const char* icon,
            ImU32 accentColor,
            const char* text,
            ImGuiID selectableId,
            bool* isSelected,
            const asset_registry& registry,
            rename_context* renameCtx = nullptr)
        {
            bool isPressed = false;

            const auto cursorPosition = ImGui::GetCursorScreenPos();

            const auto& style = ImGui::GetStyle();

            const auto selectableSize = ImVec2(ImGui::GetContentRegionAvail().x,
                g_BigIconsFontSize + ImGui::GetTextLineHeightWithSpacing() + style.ItemInnerSpacing.y * 2);

            ImGui::PushID(selectableId);

            ImGui::BeginGroup();

            isPressed = ImGui::Selectable("##select",
                isSelected,
                ImGuiSelectableFlags_AllowOverlap | ImGuiSelectableFlags_AllowDoubleClick,
                selectableSize);

            const auto selectableItem = ImGui::GetCurrentContext()->LastItemData;

            ImGui::SetCursorScreenPos(cursorPosition);

            {
                const f32 itemPosX = cursorPosition.x;
                const f32 itemPosY = cursorPosition.y;

                ImGui::PushClipRect(ImVec2{itemPosX, itemPosY},
                    {itemPosX + selectableSize.x, itemPosY + selectableSize.y},
                    true);

                ImGui::PushFont(nullptr, g_BigIconsFontSize);
                ImGui::PushStyleColor(ImGuiCol_Text, iconColor);

                const f32 iconTextWidth = ImGui::CalcTextSize(icon).x;

                const f32 iconTextPosition = cursorPosition.x + (selectableSize.x - iconTextWidth) * .5f;

                // Align the icon to the center of the button
                ImGui::SetCursorScreenPos({iconTextPosition, ImGui::GetCursorScreenPos().y});
                ImGui::TextUnformatted(icon);

                ImGui::PopStyleColor();
                ImGui::PopFont();

                if (!renameCtx)
                {
                    // Center align the label as well, unless the text is too big, then let it clip on the right
                    const f32 labelTextWidth = ImGui::CalcTextSize(text).x;
                    const f32 labelTextPosition = labelTextWidth > selectableSize.x
                        ? cursorPosition.x
                        : cursorPosition.x + (selectableSize.x - labelTextWidth) * .5f;

                    ImGui::SetCursorScreenPos({labelTextPosition, ImGui::GetCursorScreenPos().y});
                    ImGui::TextUnformatted(text);
                }
                else
                {
                    if (renameCtx->isAppearing)
                    {
                        ImGui::SetKeyboardFocusHere();
                        ImGui::SetScrollHereY();
                        renameCtx->isAppearing = false;
                    }

                    ImGui::SetNextItemWidth(selectableSize.x);

                    if (ImGui::InputText("##renameCtx",
                            renameCtx->buffer,
                            array_size(renameCtx->buffer),
                            ImGuiInputTextFlags_EnterReturnsTrue))
                    {
                        renameCtx->stop_renaming(registry, true);
                    }
                    else if (ImGui::IsItemFocused() && ImGui::IsKeyPressed(ImGuiKey_Escape) ||
                        ImGui::IsItemDeactivated())
                    {
                        renameCtx->stop_renaming(registry, false);
                    }
                }

                ImDrawList* const drawList = ImGui::GetWindowDrawList();

                const f32 triangleSize = 5.f;

                const ImVec2 v1{itemPosX + selectableSize.x - triangleSize, itemPosY};
                const ImVec2 v2{itemPosX + selectableSize.x, itemPosY};
                const ImVec2 v3{itemPosX + selectableSize.x, itemPosY + triangleSize};

                drawList->AddTriangleFilled(v1, v2, v3, accentColor);

                ImGui::PopClipRect();
            }

            ImGui::SetCursorScreenPos(cursorPosition);

            ImGui::EndGroup();

            ImGui::SetLastItemData(selectableItem.ID,
                selectableItem.ItemFlags,
                selectableItem.StatusFlags,
                selectableItem.Rect);

            isPressed = isPressed && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);

            ImGui::PopID();

            return isPressed;
        }

        struct asset_source_entry
        {
            string rootAssetPath;
            filesystem::directory_watcher assetDirWatcher;
            deque<directory_tree_entry> directoryTree;
        };
    }

    struct asset_browser::impl
    {
        asset_registry* registry{};
        asset_editor_manager* assetEditors{};
        frame_graph* frameGraph{};
        oblo_ui_host uiHost;
        char searchBuf[128]{};
        u32 searchLen{0};
        ::oblo::ui::text_input_state searchState{};
        ::oblo::ui::text_input_state renameInputState{};
        u32 renameLen{0};
        ::oblo::ui::layout_id lastClickedCard{};
        f32 doubleClickTimer{0.f};
        string_builder currentAssetPath;
        uuid expandedAsset{};
        deque<create_menu_item> createMenu;
        u32 contextMenuEntry{~u32{}};
        bool contextMenuGrid{};

        dynamic_array<asset_source_entry> assetRepositories;

        std::unordered_map<string_builder, asset_browser_directory, hash<string_builder>> assetBrowserEntries;

        u64 lastVersionId;

        const asset_browser_entry* selectedEntry{};
        const asset_browser_entry* activeRenameEntry{};

        string requestedDelete;
        asset_browser_entry_kind requestedDeleteEntryKind{};

        rename_context renameCtx;

        void populate_asset_editors();
        void draw_popup_menu();

        void build_directory_tree(asset_source_entry& repo);
        asset_browser_directory& get_or_build(const string_builder& p);

        void draw_modals();
        void draw_directory_tree_panel();
        void draw_main_panel(const window_update_context& ctx);
        void draw_oblo_ui(const window_update_context& ctx);

        void find_first_available(string_builder& builder, string_view extension);

        void delete_entry(const asset_browser_entry& entry);

        bool is_selected(const asset_browser_entry* other) const;
        void replace_selection(const asset_browser_entry* newSelection);

        void move_asset_to_directory(const uuid assetId, cstring_view directory);
        void move_directory_to_directory(cstring_view src, cstring_view dst);
    };

    asset_browser::asset_browser() = default;
    asset_browser::~asset_browser()
    {
        if (m_impl && m_impl->frameGraph)
        {
            m_impl->uiHost.shutdown(*m_impl->frameGraph);
        }
    }

    void asset_browser::init(const window_update_context& ctx)
    {
        m_impl = allocate_unique<impl>();

        m_impl->registry = ctx.services.find<asset_registry>();
        OBLO_ASSERT(m_impl->registry);

        m_impl->assetEditors = ctx.services.find<asset_editor_manager>();
        OBLO_ASSERT(m_impl->assetEditors);

        m_impl->frameGraph = ctx.services.find<frame_graph>();
        if (m_impl->frameGraph)
        {
            m_impl->uiHost.init(*m_impl->frameGraph);
        }

        deque<hashed_string_view> sources;
        m_impl->registry->get_asset_source_names(sources);

        m_impl->assetRepositories.reserve(sources.size());

        string_builder assetPathBuilder;
        string_builder rootFSPath;

        for (auto& source : sources)
        {
            auto& repo = m_impl->assetRepositories.emplace_back();

            repo.rootAssetPath = assetPathBuilder.clear().format("{}{}", asset_path_prefix, source);

            rootFSPath.clear();
            m_impl->registry->resolve_asset_path(rootFSPath, repo.rootAssetPath);
            rootFSPath.make_canonical_path();

            if (!repo.assetDirWatcher.init({
                    .path = rootFSPath.view(),
                    .isRecursive = true,
                }))
            {
                log::debug("Asset browser failed to start watch on \"{}\"", rootFSPath);
            }
        }

        m_impl->populate_asset_editors();
    }

    bool asset_browser::update(const window_update_context& ctx)
    {
        bool open{true};

        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));

        i32 varsToPop = 1;

        if (ImGui::Begin("Asset Browser", &open, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse))
        {
            ImGui::PopStyleVar(varsToPop);

            m_impl->draw_modals();

            --varsToPop;

            bool requiresRefresh{};

            for (auto& repo : m_impl->assetRepositories)
            {
                if (!repo.assetDirWatcher.process([&](auto&&) { requiresRefresh = true; }))
                {
                    log::debug("Asset browser watch processing on \"{}\" failed", repo.assetDirWatcher.get_directory());
                }

                if (repo.directoryTree.empty() || requiresRefresh)
                {
                    m_impl->build_directory_tree(repo);
                }
            }

            if (const auto vId = m_impl->registry->get_version_id(); requiresRefresh || m_impl->lastVersionId != vId)
            {
                m_impl->assetBrowserEntries.clear();
                m_impl->lastVersionId = vId;
            }

            if (m_impl->currentAssetPath.empty() && !m_impl->assetRepositories.empty())
            {
                m_impl->currentAssetPath = m_impl->assetRepositories.front().rootAssetPath;
            }

            m_impl->draw_oblo_ui(ctx);
        }

        ImGui::End();

        ImGui::PopStyleVar(varsToPop);

        return open;
    }

    void asset_browser::impl::build_directory_tree(asset_source_entry& repo)
    {
        renameCtx.stop_renaming(*registry, false);
        replace_selection(nullptr);
        repo.directoryTree.clear();

        std::error_code ec;

        struct queue_item
        {
            string assetPath;
            i64 parent{-1};
        };

        deque<queue_item> queue;
        queue.emplace_back(repo.rootAssetPath, -1);

        string_builder fileSystemPath;

        string_builder currentPath;

        while (!queue.empty())
        {
            auto& dir = queue.front();

            const u32 entryIdx = repo.directoryTree.size32();

            auto& entry = repo.directoryTree.emplace_back();
            entry.assetPath = dir.assetPath;

            entry.firstChild = repo.directoryTree.size32() + queue.size32() - 1;

            const bool isAssetDir = registry->resolve_asset_path(fileSystemPath.clear(), dir.assetPath);
            OBLO_ASSERT(isAssetDir);

            if (isAssetDir)
            {
                for (auto&& fsEntry :
                    std::filesystem::directory_iterator{std::filesystem::path{fileSystemPath.c_str()}, ec})
                {
                    const auto& p = fsEntry.path();

                    if (std::filesystem::is_directory(p))
                    {
                        currentPath.clear().append(dir.assetPath).append("/").append(p.filename().u8string().c_str());
                        queue.emplace_back(currentPath.as<string>(), entryIdx);
                    }
                }
            }

            entry.lastChild = repo.directoryTree.size32() + queue.size32() - 1;

            queue.pop_front();
        }
    }

    asset_browser_directory& asset_browser::impl::get_or_build(const string_builder& assetDir)
    {
        OBLO_ASSERT(assetDir.view().starts_with(asset_path_prefix));

        std::error_code ec;

        // TODO: if it's not in the asset directory, maybe return the root

        const auto [it, isNew] = assetBrowserEntries.emplace(assetDir, asset_browser_directory{});
        auto& abDir = it->second;

        if (!isNew)
        {
            return abDir;
        }

        const bool isRoot = filesystem::filename(assetDir).begin() == assetDir.begin();
        abDir.isRoot = isRoot;

        dynamic_array<uuid> artifacts;
        artifacts.reserve(128);

        string_builder resolvedDirectory;
        registry->resolve_asset_path(resolvedDirectory, assetDir.view());

        string_builder assetSourcePath;

        for (auto&& fsEntry : std::filesystem::directory_iterator{resolvedDirectory.as<std::string>(), ec})
        {
            const auto& p = fsEntry.path();

            if (std::filesystem::is_directory(p))
            {
                auto name = p.filename().stem();

                auto& e = abDir.entries.emplace_back();
                e.kind = asset_browser_entry_kind::directory;
                e.assetPath.append(assetDir).append("/").append(name.c_str());
                e.name.append(name.native().c_str());
            }
            else if (p.extension() == AssetMetaExtension.c_str())
            {
                auto name = p.filename().stem();

                auto& e = abDir.entries.emplace_back();
                e.kind = asset_browser_entry_kind::asset;
                e.assetPath.append(assetDir).append("/").append(name.c_str());
                e.name.append(name.native().c_str());

                uuid assetId;

                if (!registry->find_asset_by_path(e.assetPath, assetId, e.meta))
                {
                    OBLO_ASSERT(false);
                    abDir.entries.pop_back();
                    continue;
                }

                if (registry->find_asset_artifacts(e.meta.assetId, artifacts))
                {
                    for (const auto& artifactId : artifacts)
                    {
                        auto& artifactEntry = e.artifacts.emplace_back();

                        if (!registry->find_artifact_by_id(artifactId, artifactEntry))
                        {
                            e.artifacts.pop_back();
                        }
                    }
                }

                registry->get_source_path(e.meta.assetId, assetSourcePath.clear());

                if (!assetSourcePath.empty())
                {
                    const string_view ext = filesystem::extension(assetSourcePath.view());
                    e.assetColorIdx = hash<string_view>{}(ext) % array_size(g_Colors);
                }
            }
        }

        return abDir;
    }

    void asset_browser::impl::draw_modals()
    {
        if (!requestedDelete.empty())
        {
            constexpr const char* deletePopup = "Delete";

            bool isOpen = true;

            if (!ImGui::IsPopupOpen(deletePopup))
            {
                ImGui::OpenPopup(deletePopup);
            }

            if (ImGui::BeginPopupModal(deletePopup,
                    &isOpen,
                    ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings))
            {
                string_builder builder;
                builder.format("Are you sure you want to delete \"{}\"?",
                    filesystem::filename(requestedDelete.as<cstring_view>()));

                ImGui::TextUnformatted(builder.c_str());
                ImGui::Dummy(ImVec2{0, 8});

                if (ImGui::IsWindowAppearing())
                {
                    ImGui::SetKeyboardFocusHere();
                }

                ImGui::SetItemDefaultFocus();

                if (ImGui::Button("Yes", ImVec2(120, 0)))
                {
                    string_builder fileSystemPath;

                    const bool resolved = requestedDeleteEntryKind == asset_browser_entry_kind::asset
                        ? registry->resolve_asset_meta_path(fileSystemPath, requestedDelete)
                        : registry->resolve_asset_path(fileSystemPath, requestedDelete);

                    if (!resolved || !filesystem::remove_all(fileSystemPath).value_or(false))
                    {
                        log::error("Failed to delete \"{}\"", requestedDelete);
                    }

                    ImGui::CloseCurrentPopup();
                    requestedDelete.clear();
                }

                ImGui::SameLine();

                if (ImGui::Button("No", ImVec2(120, 0)))
                {
                    requestedDelete.clear();
                    ImGui::CloseCurrentPopup();
                }

                ImGui::EndPopup();
            }
        }
    }

    void asset_browser::impl::draw_directory_tree_panel()
    {
        if (!ImGui::BeginChild("#tree_panel", ImVec2{150, 0}, true))
        {
            ImGui::EndChild();
            return;
        }

        string_builder b;

        struct draw_node_info
        {
            usize index;
            u32 ancestorsToPop;
        };

        deque<draw_node_info> stack;

        for (auto& repo : assetRepositories)
        {
            if (!repo.directoryTree.empty())
            {
                stack.push_back_default() = {
                    .index = 0,
                    .ancestorsToPop = 0,
                };
            }

            while (!stack.empty())
            {
                const draw_node_info info = stack.back();
                stack.pop_back();

                const auto& e = repo.directoryTree[info.index];

                auto assetPathDirName = filesystem::filename(e.assetPath.view());

                if (info.index == 0)
                {
                    OBLO_ASSERT(assetPathDirName.starts_with(asset_path_prefix));
                    assetPathDirName.remove_prefix(asset_path_prefix.size());
                }

                b.clear().format(ICON_FA_FOLDER " {}##{}", assetPathDirName, e.assetPath);

                i32 nodeFlags = ImGuiTreeNodeFlags_SpanFullWidth | ImGuiTreeNodeFlags_OpenOnArrow |
                    (info.index == 0 ? ImGuiTreeNodeFlags_DefaultOpen : 0);

                const bool isLeaf = e.firstChild == e.lastChild;

                if (isLeaf)
                {
                    nodeFlags |= ImGuiTreeNodeFlags_Leaf;
                }

                if (e.assetPath == currentAssetPath)
                {
                    nodeFlags |= ImGuiTreeNodeFlags_Selected;
                }

                const bool expanded = ImGui::TreeNodeEx(b.c_str(), nodeFlags);

                if (ImGui::IsItemActivated())
                {
                    currentAssetPath = e.assetPath;
                }

                if (ImGui::BeginDragDropSource())
                {
                    ImGui::SetDragDropPayload("oblo::assetdir", e.assetPath.c_str(), e.assetPath.size() + 1);

                    ImGui::EndDragDropSource();
                }

                if (ImGui::BeginDragDropTarget())
                {
                    if (auto* const assetPayload = ImGui::AcceptDragDropPayload(payloads::Asset))
                    {
                        const uuid id = payloads::unpack_asset(assetPayload->Data);
                        move_asset_to_directory(id, e.assetPath);
                    }
                    else if (auto* const assetDirPayload = ImGui::AcceptDragDropPayload("oblo::assetdir"))
                    {
                        const char* const src = static_cast<const char*>(assetDirPayload->Data);
                        move_directory_to_directory(src, e.assetPath);
                    }

                    ImGui::EndDragDropTarget();
                }

                u32 nodesToPop = info.ancestorsToPop;

                if (expanded)
                {
                    ++nodesToPop;

                    const auto firstChildIdx = stack.size();

                    const u32 childrenCount = e.lastChild - e.firstChild;

                    for (u32 i = 1; i <= childrenCount; ++i)
                    {
                        const u32 reverseIndex = e.lastChild - i;
                        stack.emplace_back(reverseIndex);
                    }

                    // The first will be processed last
                    if (firstChildIdx != stack.size())
                    {
                        stack[firstChildIdx].ancestorsToPop = nodesToPop;
                    }
                }

                if (isLeaf || !expanded)
                {
                    for (u32 i = 0; i < nodesToPop; ++i)
                    {
                        ImGui::TreePop();
                    }
                }
            }
        }

        ImGui::EndChild();
    }

    namespace
    {
        i32 setup_table_style()
        {
            const ImVec4 windowColor = ImGui::GetStyle().Colors[ImGuiCol_WindowBg];

            ImGui::PushStyleColor(ImGuiCol_TableRowBg, windowColor);
            ImGui::PushStyleColor(ImGuiCol_TableRowBgAlt, windowColor);
            ImGui::PushStyleColor(ImGuiCol_TableBorderLight, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
            ImGui::PushStyleColor(ImGuiCol_TableBorderStrong, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));

            return 4;
        }
    }

    namespace
    {
        struct dynamic_table_layout
        {
            u32 columns;

            u32 currentColumnIndex;

            void init(u32 cols)
            {
                columns = cols;
                currentColumnIndex = cols - 1;
            }

            void next_element()
            {
                if (++currentColumnIndex == columns)
                {
                    currentColumnIndex = 0;

                    ImGui::TableNextRow();
                }

                ImGui::TableNextColumn();
            }
        };
    }

    void asset_browser::impl::draw_main_panel(const window_update_context& ctx)
    {
        if (!ImGui::BeginChild("#main_panel") || currentAssetPath.empty())
        {
            ImGui::EndChild();
            return;
        }

        const bool hasFocus = ImGui::IsWindowFocused();

        draw_popup_menu();

        string_builder builder;

        const asset_browser_directory& dir = get_or_build(currentAssetPath);

        const f32 entryWidth = g_BigIconsFontSize + 4.f * ImGui::GetStyle().ItemSpacing.x;

        u32 columns = max(u32(ImGui::GetContentRegionAvail().x / entryWidth), 1u);

        const i32 styleVars = setup_table_style();

        if (ImGui::BeginTable("#grid", columns, ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders))
        {
            for (u32 i = 0; i < columns; ++i)
            {
                builder.format("##col{}", i);
                ImGui::TableSetupColumn(builder.c_str());
            }

            dynamic_table_layout layout;
            layout.init(columns);

            if (!dir.isRoot)
            {
                layout.next_element();

                if (bool isSelected = false; big_icon_widget(g_DirectoryColor,
                        ICON_FA_ARROW_LEFT,
                        g_Transparent,
                        "Back",
                        ImGui::GetID("##back"),
                        &isSelected,
                        *registry))
                {
                    currentAssetPath.parent_path();
                }

                if (ImGui::BeginItemTooltip())
                {
                    ImGui::TextUnformatted("Back to parent folder");
                    ImGui::EndTooltip();
                }
            }

            for (const auto& entry : dir.entries)
            {
                layout.next_element();

                switch (entry.kind)
                {
                case asset_browser_entry_kind::directory: {
                    builder.clear().format("##{}", entry.assetPath);

                    ImGui::PushID(builder.c_str());

                    bool isSelected = is_selected(&entry);

                    auto* const entryRename = renameCtx.is_renaming(&entry) ? &renameCtx : nullptr;

                    if (big_icon_widget(g_DirectoryColor,
                            ICON_FA_FOLDER,
                            g_Transparent,
                            entry.name.c_str(),
                            ImGui::GetID("##dir"),
                            &isSelected,
                            *registry,
                            entryRename))
                    {
                        currentAssetPath = entry.assetPath;
                    }

                    if (isSelected)
                    {
                        replace_selection(&entry);
                    }

                    if (ImGui::BeginDragDropTarget())
                    {
                        if (auto* const assetPayload = ImGui::AcceptDragDropPayload(payloads::Asset))
                        {
                            const uuid id = payloads::unpack_asset(assetPayload->Data);
                            move_asset_to_directory(id, entry.assetPath);
                        }
                        else if (auto* const assetDirPayload = ImGui::AcceptDragDropPayload("oblo::assetdir"))
                        {
                            const char* const src = static_cast<const char*>(assetDirPayload->Data);
                            move_directory_to_directory(src, entry.assetPath);
                        }

                        ImGui::EndDragDropTarget();
                    }

                    if (ImGui::BeginDragDropSource())
                    {
                        ImGui::SetDragDropPayload("oblo::assetdir",
                            entry.assetPath.c_str(),
                            entry.assetPath.size() + 1);

                        ImGui::EndDragDropSource();
                    }

                    if (ImGui::BeginPopupContextItem("##dirctx"))
                    {
                        // The popup actually refers to the asset we release right click on, make it clear through
                        // selection
                        replace_selection(&entry);

                        if (ImGui::MenuItem("Rename"))
                        {
                            renameCtx.start_renaming(*registry, &entry);
                        }

                        if (ImGui::MenuItem("Delete"))
                        {
                            delete_entry(*selectedEntry);
                        }

                        if (ImGui::MenuItem("Open in Explorer"))
                        {
                            string_builder fileSystemPath;
                            registry->resolve_asset_path(fileSystemPath, entry.assetPath.view());

                            platform::open_folder(fileSystemPath.view());
                        }

                        ImGui::EndPopup();
                    }

                    if (ImGui::BeginItemTooltip())
                    {
                        ImGui::TextUnformatted(entry.name.c_str());
                        ImGui::EndTooltip();
                    }

                    ImGui::PopID();
                }

                break;
                case asset_browser_entry_kind::asset: {
                    const asset_meta& meta = entry.meta;

                    ImGui::PushID(int(hash_all<std::hash>(meta.assetId)));

                    builder.clear().format("##{}", entry.assetPath);

                    const auto assetColor = g_Colors[entry.assetColorIdx];

                    bool isSelected = is_selected(&entry);

                    auto* const entryRename = renameCtx.is_renaming(&entry) ? &renameCtx : nullptr;

                    const bool isPressed = big_icon_widget(g_FileColor,
                        ICON_FA_FILE,
                        assetColor,
                        entry.name.c_str(),
                        ImGui::GetID(builder.c_str()),
                        &isSelected,
                        *registry,
                        entryRename);

                    if (ImGui::BeginItemTooltip())
                    {
                        ImGui::TextUnformatted(entry.name.c_str());

                        string_builder uuidStr;
                        uuidStr.format("{}", meta.assetId);

                        ImGui::TextDisabled("%s", uuidStr.c_str());

                        ImGui::EndTooltip();
                    }

                    if (isSelected)
                    {
                        replace_selection(&entry);
                    }

                    if (isPressed)
                    {
                        bool shouldExpandAsset = true;

                        if (!meta.nativeAssetType.is_nil())
                        {
                            const auto r =
                                assetEditors->open_asset(ctx.windowManager, meta.assetId, meta.nativeAssetType);

                            shouldExpandAsset =
                                !r.has_value() && r.error() == asset_editor_manager::open_error::no_such_type;
                        }

                        if (shouldExpandAsset)
                        {
                            expandedAsset = expandedAsset == meta.assetId ? uuid{} : meta.assetId;
                        }
                    }
                    else if (ImGui::BeginDragDropSource())
                    {
                        const auto payload = payloads::pack_artifact(meta.assetId);
                        ImGui::SetDragDropPayload(payloads::Asset, &payload, sizeof(drag_and_drop_payload));
                        ImGui::EndDragDropSource();
                    }

                    if (ImGui::BeginPopupContextItem("##assetctx"))
                    {
                        // The popup actually refers to the asset we release right click on, make it clear through
                        // selection
                        replace_selection(&entry);

                        if (ImGui::MenuItem("Rename"))
                        {
                            renameCtx.start_renaming(*registry, &entry);
                        }

                        if (ImGui::MenuItem("Delete"))
                        {
                            delete_entry(entry);
                        }

                        if (ImGui::MenuItem("Reimport"))
                        {
                            if (!registry->process(meta.assetId))
                            {
                                log::error("Failed to reimport {}", meta.assetId);
                            }
                        }

                        if (ImGui::MenuItem("Open Source in Explorer"))
                        {
                            string_builder sourcePath;
                            if (registry->get_source_directory(meta.assetId, sourcePath))
                            {
                                platform::open_folder(sourcePath.view());
                            }
                        }

                        if (ImGui::MenuItem("Open Artifact Directory in Explorer"))
                        {
                            buffered_array<uuid, 16> artifacts;

                            if (!registry->find_asset_artifacts(meta.assetId, artifacts) || artifacts.empty())
                            {
                                log::error("Can't open artifact directory: no artifact found");
                            }
                            else
                            {
                                string_builder artifactPath;

                                if (registry->get_artifact_path(artifacts.front(), artifactPath))
                                {
                                    artifactPath.parent_path();
                                    platform::open_folder(artifactPath.view());
                                }
                            }
                        }

                        ImGui::EndPopup();
                    }

                    ImGui::PopID();

                    if (expandedAsset == meta.assetId)
                    {
                        for (const auto& artifactMeta : entry.artifacts)
                        {
                            layout.next_element();

                            ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg,
                                ImGui::GetColorU32(ImGuiCol_FrameBgActive));

                            ImGui::PushID(int(hash_all<std::hash>(artifactMeta.artifactId)));

                            const auto artifactName =
                                artifactMeta.name.empty() ? "Unnamed Artifact" : artifactMeta.name.c_str();

                            const auto artifactColorId = hash_all<hash>(artifactMeta.type) % array_size(g_Colors);
                            const auto artifactColor = g_Colors[artifactColorId];

                            const bool isPressed = big_icon_widget(g_FileColor,
                                ICON_FA_FILE_LINES,
                                artifactColor,
                                artifactName,
                                ImGui::GetID(builder.c_str()),
                                &isSelected,
                                *registry);

                            if (!artifactMeta.artifactId.is_nil() && ImGui::BeginDragDropSource())
                            {
                                const auto payload = payloads::pack_artifact(artifactMeta.artifactId);
                                ImGui::SetDragDropPayload(payloads::Artifact, &payload, sizeof(drag_and_drop_payload));
                                ImGui::EndDragDropSource();
                            }

                            if (isPressed)
                            {
                                assetEditors
                                    ->open_resource(ctx.windowManager, artifactMeta.artifactId, artifactMeta.type)
                                    .value_or(no_error);
                            }

                            if (ImGui::BeginItemTooltip())
                            {
                                ImGui::TextUnformatted(artifactName);

                                string_builder uuidStr;
                                uuidStr.format("{}", artifactMeta.artifactId);

                                ImGui::TextDisabled("%s", uuidStr.c_str());

                                ImGui::EndTooltip();
                            }

                            if (ImGui::BeginPopupContextItem("##artifactctx"))
                            {
                                if (ImGui::MenuItem("Open Artifact in Explorer"))
                                {
                                    string_builder artifactPath;
                                    if (registry->get_artifact_path(artifactMeta.artifactId, artifactPath))
                                    {
                                        artifactPath.parent_path();
                                        platform::open_folder(artifactPath.view());
                                    }
                                }

                                ImGui::EndPopup();
                            }

                            ImGui::PopID();
                        }
                    }
                }
                break;
                }
            }

            ImGui::EndTable();
        }

        ImGui::PopStyleColor(styleVars);

        if (hasFocus)
        {
            if (selectedEntry)
            {
                if (ImGui::IsKeyPressed(ImGuiKey_Delete))
                {
                    delete_entry(*selectedEntry);
                }

                if (ImGui::IsKeyPressed(ImGuiKey_F2))
                {
                    renameCtx.start_renaming(*registry, selectedEntry);
                }
            }
        }

        ImGui::EndChild();
    }

    void asset_browser::impl::find_first_available(string_builder& builder, string_view extension)
    {
        constexpr u32 maxTries = 100;

        const auto currentSize = builder.size();

        u32 count = 0;

        do
        {
            builder.append(extension);

            if (!filesystem::exists(builder).value_or(true))
            {
                break;
            }

            builder.resize(currentSize);
            builder.format(" {}", ++count);

        } while (count < maxTries);
    }

    void asset_browser::impl::delete_entry(const asset_browser_entry& entry)
    {
        requestedDelete = entry.assetPath.as<string_view>();
        requestedDeleteEntryKind = entry.kind;
    }

    bool asset_browser::impl::is_selected(const asset_browser_entry* other) const
    {
        return selectedEntry == other;
    }

    void asset_browser::impl::replace_selection(const asset_browser_entry* newSelection)
    {
        if (selectedEntry != newSelection)
        {
            selectedEntry = newSelection;
        }
    }

    void asset_browser::impl::move_asset_to_directory(const uuid assetId, cstring_view directory)
    {
        bool success = false;

        asset_meta assetMeta;

        if (registry->find_asset_by_id(assetId, assetMeta))
        {
            string_builder newPath{directory};
            string_builder newFsPath;
            string_builder oldPath;
            string_builder oldFsPath;

            if (registry->get_asset_path(assetId, oldPath) &&
                registry->get_asset_name(assetId, newPath.append_path_separator('/')) &&
                registry->resolve_asset_meta_path(oldFsPath, oldPath.view()) &&
                registry->resolve_asset_meta_path(newFsPath, newPath.view()))
            {
                success = filesystem::rename(oldFsPath, newFsPath).value_or(false);
            }
        }

        if (!success)
        {
            log::error("Failed to move asset {} to \"{}\"", assetId, directory);
        }
    }

    void asset_browser::impl::move_directory_to_directory(cstring_view src, cstring_view dst)
    {
        bool success = false;

        string_builder oldPath;
        string_builder newPath;

        if (registry->resolve_asset_path(oldPath, src) && registry->resolve_asset_path(newPath, dst))
        {
            newPath.append_path(filesystem::filename(oldPath));

            success = filesystem::rename(oldPath, newPath).value_or(false);
        }

        if (!success)
        {
            log::error("Failed to move directory \"{}\" to \"{}\"", src, dst);
        }
    }

    bool rename_context::is_renaming() const
    {
        return activeRenameEntry != nullptr;
    }

    bool rename_context::is_renaming(const asset_browser_entry* other) const
    {
        return activeRenameEntry == other;
    }

    void rename_context::start_renaming(const asset_registry& registry, const asset_browser_entry* other)
    {
        if (is_renaming())
        {
            stop_renaming(registry, false);
        }

        activeRenameEntry = other;

        if (activeRenameEntry)
        {
            init(activeRenameEntry->name.view());
        }
    }

    void rename_context::stop_renaming(const asset_registry& registry, bool apply)
    {
        if (!activeRenameEntry)
        {
            return;
        }

        if (apply)
        {
            string_builder newName = activeRenameEntry->assetPath;
            newName.parent_path().append_path(buffer);

            string_builder oldFsName;
            string_builder newFsName;

            if (activeRenameEntry->kind == asset_browser_entry_kind::asset)
            {
                registry.resolve_asset_meta_path(oldFsName, activeRenameEntry->assetPath.view());
                registry.resolve_asset_meta_path(newFsName, newName.view());
            }
            else
            {
                registry.resolve_asset_path(oldFsName, activeRenameEntry->assetPath.view());
                registry.resolve_asset_path(newFsName, newName.view());
            }

            if (!filesystem::rename(oldFsName, newFsName).value_or(false))
            {
                log::debug("Failed to rename \"{}\" to \"{}\"", activeRenameEntry->assetPath, newName);
            }
        }

        activeRenameEntry = nullptr;
    }

    void asset_browser::impl::populate_asset_editors()
    {
        auto& mm = module_manager::get();

        deque<asset_editor_descriptor> createDescs;

        for (auto* const createProvider : mm.find_services<asset_editor_provider>())
        {
            createDescs.clear();
            createProvider->fetch(createDescs);

            for (const auto& desc : createDescs)
            {
                auto* const nativeDesc = registry->find_native_asset_type(desc.assetType);

                if (!nativeDesc || !nativeDesc->create)
                {
                    continue;
                }

                // Ignoring category for now
                createMenu.emplace_back(desc.name, desc.assetType);
            }
        }
    }

    void asset_browser::impl::draw_popup_menu()
    {
        if (ImGui::BeginPopupContextWindow())
        {
            if (ImGui::MenuItem("Import"))
            {
                string_builder file;

                if (platform::open_file_dialog(file))
                {
                    const auto filename = filesystem::stem(filesystem::filename(file.view()));

                    string_builder available;
                    registry->resolve_asset_path(available, currentAssetPath.view());

                    available.append_path(filename);
                    find_first_available(available, AssetMetaExtension);

                    const auto r = registry->import(file.view(),
                        currentAssetPath.view(),
                        filesystem::stem(filesystem::filename(available.view())),
                        data_document{});

                    if (!r)
                    {
                        log::error("No importer was found for \"{}\"", file);
                    }
                }
            }

            if (!createMenu.empty() && ImGui::BeginMenu("New"))
            {
                if (ImGui::MenuItem("Folder"))
                {
                    string_builder directory;
                    registry->resolve_asset_path(directory, currentAssetPath.view());

                    directory.append_path("New Folder");

                    find_first_available(directory, "");

                    if (!filesystem::create_directories(directory))
                    {
                        log::error("Failed to create new directory \"{}\"", directory);
                    }
                }

                if (ImGui::BeginMenu("Asset"))
                {
                    for (const auto& item : createMenu)
                    {
                        if (ImGui::MenuItem(item.name.c_str()))
                        {
                            string_builder fileSystemPath;
                            registry->resolve_asset_path(fileSystemPath, currentAssetPath.view());

                            fileSystemPath.append_path("New ").append(item.name);

                            find_first_available(fileSystemPath, AssetMetaExtension);

                            const auto* desc = registry->find_native_asset_type(item.assetTypeId);
                            OBLO_ASSERT(desc);

                            const auto r = registry->create_asset(desc->create(desc->userdata),
                                currentAssetPath.view(),
                                filesystem::stem(filesystem::filename(fileSystemPath.view())));

                            if (!r)
                            {
                                log::error("Failed to create new asset \"{}\"", item.name);
                            }
                        }
                    }

                    ImGui::EndMenu();
                }

                ImGui::EndMenu();
            }

            if (ImGui::MenuItem("Open in Explorer"))
            {
                string_builder fileSystemPath;
                registry->resolve_asset_path(fileSystemPath, currentAssetPath.view());

                platform::open_folder(fileSystemPath.view());
            }

            ImGui::EndPopup();
        }
    }

    void asset_browser::impl::draw_oblo_ui(const window_update_context& ctx)
    {
        if (!frameGraph || !uiHost.begin_frame(ImGui::GetIO().DeltaTime))
        {
            return;
        }

        namespace u = ::oblo::ui;
        u::context& uiCtx = uiHost.ui();
        const u::theme& t = uiCtx.get_theme();

        if (doubleClickTimer > 0.f)
        {
            doubleClickTimer = max(0.f, doubleClickTimer - uiCtx.dt_seconds());
            if (doubleClickTimer == 0.f)
            {
                lastClickedCard = {};
            }
        }

        if (selectedEntry && !renameCtx.is_renaming() && uiCtx.key_pressed_this_frame(keyboard_key::f2))
        {
            renameCtx.start_renaming(*registry, selectedEntry);
            renameLen = u32(std::strlen(renameCtx.buffer));
            renameInputState = {.cursor = renameLen, .focused = true, .selectAll = true};
        }

        auto u32_to_color = [](u32 abgr) -> u::color
        {
            return {
                f32(abgr & 0xFFu) / 255.f,
                f32((abgr >> 8) & 0xFFu) / 255.f,
                f32((abgr >> 16) & 0xFFu) / 255.f,
                f32((abgr >> 24) & 0xFFu) / 255.f,
            };
        };

        auto matches_search = [&](string_view name) -> bool
        {
            if (searchLen == 0)
            {
                return true;
            }
            const string_view needle{searchBuf, searchLen};
            if (needle.size() > name.size())
            {
                return false;
            }
            for (usize i = 0; i + needle.size() <= name.size(); ++i)
            {
                bool ok = true;
                for (usize j = 0; j < needle.size(); ++j)
                {
                    if (std::tolower(u8(name[i + j])) != std::tolower(u8(needle[j])))
                    {
                        ok = false;
                        break;
                    }
                }
                if (ok)
                {
                    return true;
                }
            }
            return false;
        };

        {
            auto root = u::panel(uiCtx,
                uiCtx.make_id("ab_root"),
                {
                    .backgroundColor = t.windowBg,
                    .cornerRadius = 0.f,
                    .padding = {6.f, 6.f, 6.f, 6.f},
                    .direction = u::layout_direction::left_to_right,
                    .gap = 8.f,
                    .width = u::percent_size(1.f),
                    .height = u::percent_size(1.f),
                });

            // Left Sidebar: Directory Tree
            {
                auto treeScroll = u::scroll_area(uiCtx,
                    uiCtx.make_id("ab_tree"),
                    {
                        .width = u::fixed_size(220.f),
                        .height = u::percent_size(1.f),
                    });

                auto draw_dir_node = [&](auto&& self, u32 repoIdx, u32 dirIdx) -> void
                {
                    const auto& repo = assetRepositories[repoIdx];
                    const auto& dir = repo.directoryTree[dirIdx];

                    const bool selected = currentAssetPath.view() == dir.assetPath.view();

                    const string_view display = dir.assetPath.view();
                    const usize slash = display.find_last_of('/');
                    string_view leafName =
                        (slash != string_view::npos && slash + 1 < display.size()) ? display.substr(slash + 1) : display;

                    if (dirIdx == 0 && leafName.starts_with(asset_path_prefix))
                    {
                        leafName.remove_prefix(asset_path_prefix.size());
                    }

                    const u::layout_id id = uiCtx.make_id(u32(repoIdx) * 1048576u + dirIdx);
                    const bool isLeaf = dir.firstChild == dir.lastChild;

                    const bool open = u::tree_node(uiCtx,
                        id,
                        hashed_string_view{leafName},
                        {.leaf = isLeaf, .selected = selected, .defaultOpen = dirIdx == 0});

                    if (uiCtx.was_clicked(id))
                    {
                        currentAssetPath = dir.assetPath;
                        replace_selection(nullptr);
                    }

                    // Accept dropped assets and directories
                    if (uiCtx.begin_drag_drop_target(id))
                    {
                        if (const auto data = uiCtx.accept_drag_drop_payload(g_PayloadAsset); !data.empty())
                        {
                            if (data.size() >= sizeof(uuid))
                            {
                                uuid droppedId;
                                std::memcpy(&droppedId, data.data(), sizeof(uuid));
                                move_asset_to_directory(droppedId, dir.assetPath);
                            }
                        }
                        else if (const auto data = uiCtx.accept_drag_drop_payload(g_PayloadAssetDir); !data.empty())
                        {
                            move_directory_to_directory(cstring_view{reinterpret_cast<const char*>(data.data())}, dir.assetPath);
                        }
                    }

                    // Drag source for directories (payload is NUL-terminated)
                    if (!isLeaf && uiCtx.begin_drag_drop_source(id))
                    {
                        const string_view path = dir.assetPath.view();

                        dynamic_array<byte> buf;
                        buf.resize_default(path.size() + 1);
                        std::memcpy(buf.data(), path.data(), path.size());
                        buf[path.size()] = {};

                        uiCtx.set_drag_drop_payload(g_PayloadAssetDir, buf);
                    }

                    if (open)
                    {
                        for (u32 i = dir.firstChild; i < dir.lastChild; ++i)
                        {
                            self(self, repoIdx, i);
                        }

                        u::tree_pop(uiCtx);
                    }
                };

                for (u32 r = 0; r < u32(assetRepositories.size()); ++r)
                {
                    draw_dir_node(draw_dir_node, r, 0);
                }
            }

            // Right Main Area: Toolbar + Card Grid
            {
                auto rightPane = u::panel(uiCtx,
                    uiCtx.make_id("ab_right"),
                    {
                        .backgroundColor = {0.f, 0.f, 0.f, 0.f},
                        .padding = {0.f, 0.f, 0.f, 0.f},
                        .direction = u::layout_direction::top_to_bottom,
                        .gap = 6.f,
                        .width = u::percent_size(1.f),
                        .height = u::percent_size(1.f),
                    });

                // Top Toolbar: Breadcrumb + Search
                {
                    auto toolbar = u::panel(uiCtx,
                        uiCtx.make_id("ab_toolbar"),
                        {
                            .backgroundColor = t.panelBg,
                            .cornerRadius = 4.f,
                            .padding = {8.f, 8.f, 4.f, 4.f},
                            .direction = u::layout_direction::left_to_right,
                            .gap = 10.f,
                            .width = u::percent_size(1.f),
                            .height = u::fit_size(),
                            .alignment = u::alignment::center_left(),
                        });

                    u::text_input(uiCtx,
                        uiCtx.make_id("ab_search"),
                        searchBuf,
                        searchLen,
                        u32(array_size(searchBuf) - 1),
                        searchState,
                        "Filter assets..."_hsv,
                        {.width = u::fixed_size(200.f)});

                    const u::text_span pathSpans[] = {
                        {.text = "Path: ", .color = t.textDisabled},
                        {.text = currentAssetPath.view(), .color = t.accent},
                    };
                    u::rich_label(uiCtx, uiCtx.make_id("breadcrumb"), pathSpans);
                }

                // Asset Card Grid
                {
                    const u::layout_id gridScrollId = uiCtx.make_id("ab_grid");
                    auto gridScroll = u::scroll_area(uiCtx,
                        gridScrollId,
                        {.width = u::percent_size(1.f), .height = u::percent_size(1.f)});

                    u::rect gridRect{};
                    const f32 availW = uiCtx.get_last_frame_rect(gridScrollId, gridRect) ? max(gridRect.width - 28.f, 120.f) : 600.f;

                    // Dropping onto the empty grid background moves into the current directory
                    if (uiCtx.begin_drag_drop_target(gridScrollId))
                    {
                        if (const auto data = uiCtx.accept_drag_drop_payload(g_PayloadAsset); !data.empty() && data.size() >= sizeof(uuid))
                        {
                            uuid droppedId;
                            std::memcpy(&droppedId, data.data(), sizeof(uuid));

                            string_builder assetDir;
                            registry->get_asset_path(droppedId, assetDir.clear());
                            assetDir.parent_path();

                            if (assetDir.view() != currentAssetPath.view())
                            {
                                move_asset_to_directory(droppedId, currentAssetPath);
                            }
                        }
                    }
                    constexpr f32 cardW = 116.f;
                    constexpr f32 cardGap = 8.f;
                    const u32 cols = max(1u, u32((availW + cardGap) / (cardW + cardGap)));

                    auto& dir = get_or_build(currentAssetPath);
                    string_builder navigateTarget;
                    uuid openAssetId{};
                    uuid openAssetType{};

                    u32 col = 0;
                    bool rowOpen = false;
                    u32 entryIdx = 0;

                    for (const auto& entry : dir.entries)
                    {
                        ++entryIdx;
                        if (!matches_search(entry.name.view()))
                        {
                            continue;
                        }

                        if (!rowOpen)
                        {
                            u::begin_container(uiCtx.get_layout(),
                                {
                                    .direction = u::layout_direction::left_to_right,
                                    .width = u::percent_size(1.f),
                                    .height = u::fit_size(),
                                    .childGap = cardGap,
                                    .padding = {2.f, 2.f, 2.f, 2.f},
                                });
                            rowOpen = true;
                        }

                        const u::layout_id cardId = uiCtx.make_id(entryIdx + 1000u);
                        const bool selected = is_selected(&entry);
                        const bool hovered = uiCtx.is_hovered(cardId);
                        const bool isDir = entry.kind == asset_browser_entry_kind::directory;
                        const u::color accentCol =
                            isDir ? u32_to_color(g_DirectoryColor) : u32_to_color(g_Colors[entry.assetColorIdx % array_size(g_Colors)]);

                        {
                            auto card = u::container_builder{}
                                            .id(cardId)
                                            .direction(u::layout_direction::top_to_bottom)
                                            .width(u::fixed_size(cardW))
                                            .height(u::fixed_size(92.f))
                                            .background_color(selected ? t.frameBgActive : (hovered ? t.frameBgHovered : t.frameBg))
                                            .corner_radius(6.f)
                                            .border_color(selected ? t.accent : t.border)
                                            .border_width(selected ? 2.f : 1.f)
                                            .padding({8.f, 8.f, 10.f, 8.f})
                                            .align(u::alignment::center())
                                            .clip_children(true)
                                            .build(uiCtx.get_layout());

                            // Stylized vector icon (folder or asset badge)
                            if (isDir)
                            {
                                auto iconBox = u::container_builder{}
                                                   .direction(u::layout_direction::top_to_bottom)
                                                   .width(u::fixed_size(44.f))
                                                   .height(u::fixed_size(36.f))
                                                   .build(uiCtx.get_layout());

                                {
                                    auto tab = u::container_builder{}
                                                   .width(u::fixed_size(20.f))
                                                   .height(u::fixed_size(7.f))
                                                   .background_color(accentCol)
                                                   .corner_radius({3.f, 3.f, 0.f, 0.f})
                                                   .build(uiCtx.get_layout());
                                }
                                {
                                    auto body = u::container_builder{}
                                                    .width(u::fixed_size(44.f))
                                                    .height(u::fixed_size(27.f))
                                                    .background_color(accentCol)
                                                    .corner_radius({0.f, 4.f, 4.f, 4.f})
                                                    .build(uiCtx.get_layout());
                                }
                            }
                            else
                            {
                                auto iconBox = u::container_builder{}
                                                   .direction(u::layout_direction::top_to_bottom)
                                                   .width(u::fixed_size(34.f))
                                                   .height(u::fixed_size(40.f))
                                                   .background_color({0.18f, 0.20f, 0.25f, 1.f})
                                                   .corner_radius(4.f)
                                                   .border_color(accentCol)
                                                   .border_width(1.5f)
                                                   .padding({4.f, 4.f, 4.f, 4.f})
                                                   .build(uiCtx.get_layout());

                                auto strip = u::container_builder{}
                                                 .width(u::percent_size(1.f))
                                                 .height(u::fixed_size(4.f))
                                                 .background_color(accentCol)
                                                 .corner_radius(2.f)
                                                 .build(uiCtx.get_layout());
                            }

                            string_builder displayName;
                            const string_view fullName = entry.name.view();
                            const f32 maxLabelW = cardW - 18.f;
                            const auto curFont = uiCtx.get_current_font();
                            if (u::measure_text_width(uiCtx.get_layout(), entry.name.c_str(), curFont.font, curFont.fontSize) > maxLabelW)
                            {
                                string_builder probe;
                                usize bestLen = 0;
                                for (usize len = 1; len <= fullName.size(); ++len)
                                {
                                    probe.clear().append(fullName.substr(0, len)).append("...");
                                    if (u::measure_text_width(uiCtx.get_layout(), probe.c_str(), curFont.font, curFont.fontSize) <= maxLabelW)
                                    {
                                        bestLen = len;
                                    }
                                    else
                                    {
                                        break;
                                    }
                                }
                                displayName.append(fullName.substr(0, bestLen)).append("...");
                            }
                            else
                            {
                                displayName.append(fullName);
                            }

                            if (renameCtx.is_renaming(&entry))
                            {
                                u::text_input(uiCtx,
                                    uiCtx.make_id(entryIdx + 12000u),
                                    renameCtx.buffer,
                                    renameLen,
                                    u32(array_size(renameCtx.buffer) - 1),
                                    renameInputState,
                                    {},
                                    {.width = u::percent_size(1.f)});
                                renameCtx.buffer[renameLen] = '\0';

                                if (uiCtx.key_pressed_this_frame(keyboard_key::enter))
                                {
                                    renameCtx.stop_renaming(*registry, true);
                                }
                                else if (uiCtx.key_pressed_this_frame(keyboard_key::escape) || !renameInputState.focused)
                                {
                                    renameCtx.stop_renaming(*registry, false);
                                }
                            }
                            else
                            {
                                u::label(uiCtx,
                                    {},
                                    displayName.as<hashed_string_view>(),
                                    {.textColor = t.text, .padding = {0.f, 0.f, 8.f, 0.f}});
                            }
                        }

                        u::tooltip(uiCtx, cardId, entry.name.as<hashed_string_view>());

                        // Drag and drop: folders accept assets and directories, assets drag themselves
                        if (isDir)
                        {
                            if (uiCtx.begin_drag_drop_target(cardId))
                            {
                                if (const auto data = uiCtx.accept_drag_drop_payload(g_PayloadAsset);
                                    !data.empty() && data.size() >= sizeof(uuid))
                                {
                                    uuid droppedId;
                                    std::memcpy(&droppedId, data.data(), sizeof(uuid));

                                    string_builder assetDir;
                                    registry->get_asset_path(droppedId, assetDir.clear());
                                    assetDir.parent_path();

                                    if (assetDir.view() != entry.assetPath.view())
                                    {
                                        move_asset_to_directory(droppedId, entry.assetPath);
                                    }
                                }
                                else if (const auto dirData = uiCtx.accept_drag_drop_payload(g_PayloadAssetDir); !dirData.empty())
                                {
                                    move_directory_to_directory(
                                        cstring_view{reinterpret_cast<const char*>(dirData.data())}, entry.assetPath);
                                }
                            }

                            if (uiCtx.begin_drag_drop_source(cardId))
                            {
                                const string_view path = entry.assetPath.view();

                                dynamic_array<byte> buf;
                                buf.resize_default(path.size() + 1);
                                std::memcpy(buf.data(), path.data(), path.size());
                                buf[path.size()] = {};

                                uiCtx.set_drag_drop_payload(g_PayloadAssetDir, buf);
                            }
                        }
                        else if (uiCtx.begin_drag_drop_source(cardId))
                        {
                            const uuid assetId = entry.meta.assetId;
                            uiCtx.set_drag_drop_payload(
                                g_PayloadAsset, {reinterpret_cast<const byte*>(&assetId), sizeof(uuid)});
                        }

                        if (uiCtx.was_clicked(cardId) && !renameCtx.is_renaming(&entry))
                        {
                            const bool isDoubleClick = (lastClickedCard == cardId && doubleClickTimer > 0.f);
                            if (isDoubleClick)
                            {
                                lastClickedCard = {};
                                doubleClickTimer = 0.f;
                                if (isDir)
                                {
                                    navigateTarget = entry.assetPath;
                                }
                                else
                                {
                                    openAssetId = entry.meta.assetId;
                                    openAssetType = entry.meta.nativeAssetType;
                                }
                            }
                            else
                            {
                                replace_selection(&entry);
                                lastClickedCard = cardId;
                                doubleClickTimer = 0.35f;
                            }
                        }

                        if (uiCtx.right_pressed_id() == cardId)
                        {
                            contextMenuEntry = entryIdx;
                            contextMenuGrid = false;
                            replace_selection(&entry);
                        }

                        ++col;
                        if (col >= cols)
                        {
                            u::end_container(uiCtx.get_layout());
                            rowOpen = false;
                            col = 0;
                        }
                    }

                    if (rowOpen)
                    {
                        u::end_container(uiCtx.get_layout());
                    }

                    if (!navigateTarget.empty())
                    {
                        currentAssetPath = navigateTarget;
                        replace_selection(nullptr);
                    }
                    else if (!openAssetId.is_nil())
                    {
                        (void) assetEditors->open_asset(ctx.windowManager, openAssetId, openAssetType);
                    }

                    if (uiCtx.right_pressed_id() == gridScrollId)
                    {
                        contextMenuGrid = true;
                        contextMenuEntry = ~u32{};
                    }

                    // Right-click context menus (entries and grid background)
                    {
                        const u::layout_id ctxMenuId = uiCtx.make_id("ab_ctx_menu");

                        if (contextMenuGrid || contextMenuEntry != ~u32{})
                        {
                            u::open_popup(uiCtx, ctxMenuId);
                        }

                        if (contextMenuEntry != ~u32{} && contextMenuEntry < dir.entries.size())
                        {
                            auto& entry = dir.entries[contextMenuEntry];
                            const bool isDir = entry.kind == asset_browser_entry_kind::directory;
                            const auto cardId = uiCtx.make_id(contextMenuEntry + 1000u);

                            if (u::begin_popup_anchored(uiCtx, ctxMenuId, cardId))
                            {
                                if (u::menu_item(uiCtx, uiCtx.make_id("ctx_rename"), "Rename"_hsv))
                                {
                                    renameCtx.start_renaming(*registry, &entry);
                                    renameLen = u32(std::strlen(renameCtx.buffer));
                                    renameInputState = {.cursor = renameLen, .focused = true, .selectAll = true};
                                    u::close_popup(uiCtx, ctxMenuId);
                                }

                                if (u::menu_item(uiCtx, uiCtx.make_id("ctx_delete"), "Delete"_hsv))
                                {
                                    delete_entry(entry);
                                    u::close_popup(uiCtx, ctxMenuId);
                                }

                                if (!isDir)
                                {
                                    if (u::menu_item(uiCtx, uiCtx.make_id("ctx_reimport"), "Reimport"_hsv))
                                    {
                                        if (!registry->process(entry.meta.assetId))
                                        {
                                            log::error("Failed to reimport {}", entry.meta.assetId);
                                        }

                                        u::close_popup(uiCtx, ctxMenuId);
                                    }

                                    if (u::menu_item(uiCtx, uiCtx.make_id("ctx_src"), "Open Source in Explorer"_hsv))
                                    {
                                        string_builder sourcePath;

                                        if (registry->get_source_directory(entry.meta.assetId, sourcePath))
                                        {
                                            platform::open_folder(sourcePath.view());
                                        }

                                        u::close_popup(uiCtx, ctxMenuId);
                                    }

                                    if (u::menu_item(
                                            uiCtx, uiCtx.make_id("ctx_art"), "Open Artifact Directory in Explorer"_hsv))
                                    {
                                        buffered_array<uuid, 16> artifacts;

                                        if (!registry->find_asset_artifacts(entry.meta.assetId, artifacts) ||
                                            artifacts.empty())
                                        {
                                            log::error("Can't open artifact directory: no artifact found");
                                        }
                                        else
                                        {
                                            string_builder artifactPath;

                                            if (registry->get_artifact_path(artifacts.front(), artifactPath))
                                            {
                                                artifactPath.parent_path();
                                                platform::open_folder(artifactPath.view());
                                            }
                                        }

                                        u::close_popup(uiCtx, ctxMenuId);
                                    }
                                }
                                else
                                {
                                    if (u::menu_item(uiCtx, uiCtx.make_id("ctx_explore"), "Open in Explorer"_hsv))
                                    {
                                        string_builder fileSystemPath;
                                        registry->resolve_asset_path(fileSystemPath, entry.assetPath.view());
                                        platform::open_folder(fileSystemPath.view());
                                        u::close_popup(uiCtx, ctxMenuId);
                                    }
                                }

                                u::end_popup(uiCtx);
                            }
                        }
                        else if (contextMenuGrid)
                        {
                            if (u::begin_popup_anchored(uiCtx, ctxMenuId, gridScrollId))
                            {
                                if (u::menu_item(uiCtx, uiCtx.make_id("ctx_import"), "Import..."_hsv))
                                {
                                    string_builder file;

                                    if (platform::open_file_dialog(file))
                                    {
                                        const auto filename = filesystem::stem(filesystem::filename(file.view()));

                                        string_builder available;
                                        registry->resolve_asset_path(available, currentAssetPath.view());
                                        available.append_path(filename);
                                        find_first_available(available, AssetMetaExtension);

                                        const auto r = registry->import(file.view(),
                                            currentAssetPath.view(),
                                            filesystem::stem(filesystem::filename(available.view())),
                                            data_document{});

                                        if (!r)
                                        {
                                            log::error("No importer was found for \"{}\"", file);
                                        }
                                    }

                                    u::close_popup(uiCtx, ctxMenuId);
                                }

                                if (u::menu_item(uiCtx, uiCtx.make_id("ctx_newfolder"), "New Folder"_hsv))
                                {
                                    string_builder directory;
                                    registry->resolve_asset_path(directory, currentAssetPath.view());
                                    directory.append_path("New Folder");
                                    find_first_available(directory, "");

                                    if (!filesystem::create_directories(directory))
                                    {
                                        log::error("Failed to create new directory \"{}\"", directory);
                                    }

                                    u::close_popup(uiCtx, ctxMenuId);
                                }

                                if (u::menu_item(uiCtx, uiCtx.make_id("ctx_explore2"), "Open in Explorer"_hsv))
                                {
                                    string_builder fileSystemPath;
                                    registry->resolve_asset_path(fileSystemPath, currentAssetPath.view());
                                    platform::open_folder(fileSystemPath.view());
                                    u::close_popup(uiCtx, ctxMenuId);
                                }

                                u::end_popup(uiCtx);
                            }
                        }

                        if (!uiCtx.is_popup_open(ctxMenuId))
                        {
                            contextMenuGrid = false;
                            contextMenuEntry = ~u32{};
                        }
                    }
                }
            }
        }

        uiHost.end_frame(*frameGraph);
    }
}