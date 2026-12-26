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
#include <oblo/editor/providers/asset_editor_provider.hpp>
#include <oblo/editor/service_context.hpp>
#include <oblo/editor/services/asset_editor_manager.hpp>
#include <oblo/editor/ui/editor_theme.hpp>
#include <oblo/editor/ui/ui_shell.hpp>
#include <oblo/editor/window_manager.hpp>
#include <oblo/editor/window_update_context.hpp>
#include <oblo/log/log.hpp>
#include <oblo/modules/module_manager.hpp>
#include <oblo/properties/serialization/data_document.hpp>
#include <oblo/renderer/graph/frame_graph.hpp>
#include <oblo/resource/descriptors/resource_type_descriptor.hpp>
#include <oblo/resource/providers/resource_types_provider.hpp>

#include <IconsFontAwesome6.h>

namespace oblo::editor
{
    namespace
    {
        enum class asset_browser_entry_kind : u8
        {
            directory,
            asset,
        };

        enum class context_menu_kind : u8
        {
            none,
            grid,
            entry,
            artifact,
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

        struct type_filter_entry
        {
            uuid typeId{};
            string displayName;
            bool selected{false};
        };

        string format_type_display_name(string_view qualifiedName)
        {
            string_view name = qualifiedName;

            if (const usize sep = name.find_last_of(':'); sep != string_view::npos)
            {
                name = name.substr(sep + 1);
            }
            else if (const usize space = name.find_last_of(' '); space != string_view::npos)
            {
                name = name.substr(space + 1);
            }

            string_builder out;
            out.reserve(name.size());

            bool capNext = true;

            for (char c : name)
            {
                if (c == '_')
                {
                    out.append(' ');
                    capNext = true;
                }
                else
                {
                    if (capNext && c >= 'a' && c <= 'z')
                    {
                        c = char(c - 'a' + 'A');
                    }

                    out.append(c);
                    capNext = false;
                }
            }

            return out.as<string>();
        }

        struct rename_context
        {
            char buffer[255];

            bool isAppearing;

            string activeRenamePath;
            asset_browser_entry_kind activeRenameKind{};

            bool is_renaming() const;
            bool is_renaming(const asset_browser_entry* other) const;
            void start_renaming(const asset_registry& registry, const asset_browser_entry* other);
            void stop_renaming(const asset_registry& registry, bool apply);

            void init(string_view str)
            {
                constexpr auto maxLen = sizeof(buffer) - 1;
                const auto len = min<usize>(str.size(), maxLen);

                std::memcpy(buffer, str.data(), len);
                buffer[len] = '\0';

                isAppearing = true;
            }
        };

        constexpr ui::color g_DirectoryColor = {0.9020f, 0.7882f, 0.4863f, 1.0f};

        constexpr ui::color g_Colors[] = {
            {0.3490f, 0.8627f, 0.5098f, 1.0f},
            {0.4549f, 0.4588f, 0.9725f, 1.0f},
            {0.8824f, 0.7098f, 0.3451f, 1.0f},
            {0.6314f, 0.7529f, 0.1725f, 1.0f},
            {0.5608f, 0.7333f, 0.9569f, 1.0f},
            {0.0549f, 0.7647f, 0.9216f, 1.0f},
            {0.9725f, 0.5137f, 0.7490f, 1.0f},
            {0.0078f, 0.5765f, 0.9686f, 1.0f},
        };

        constexpr hashed_string_view g_PayloadAsset = "oblo::asset"_hsv;
        constexpr hashed_string_view g_PayloadAssetDir = "oblo::assetdir"_hsv;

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
        ui_shell* shell{};
        char searchBuf[128]{};
        u32 searchLen{0};
        bool renameNeedsFocus{false};
        u32 renameLen{0};
        ui::layout_id lastClickedCard{};
        f32 doubleClickTimer{0.f};
        string_builder currentAssetPath;
        uuid expandedAsset{};
        deque<create_menu_item> createMenu;
        dynamic_array<type_filter_entry> artifactTypeFilters;
        context_menu_kind contextMenuKind{context_menu_kind::none};
        h32<asset_browser_entry> contextMenuEntry{};
        uuid contextMenuArtifactId{};
        vec2 contextMenuPos{};

        dynamic_array<asset_source_entry> assetRepositories;

        unordered_map<string_builder, asset_browser_directory, hash<string_builder>> assetBrowserEntries;

        u64 lastVersionId;

        uuid selectedEntryUuid{};
        uuid selectedArtifactUuid{};
        uuid pendingSelectionAssetId{};
        uuid pendingRevealArtifactId{};
        uuid pendingScrollTargetId{};

        string requestedDelete;
        asset_browser_entry_kind requestedDeleteEntryKind{};

        rename_context renameCtx;

        void populate_asset_editors();
        void populate_type_filters();

        void build_directory_tree(asset_source_entry& repo);
        asset_browser_directory& get_or_build(const string_builder& p);

        void draw_modals();
        void draw_oblo_ui(const window_update_context& ctx);

        void find_first_available(string_builder& builder, string_view extension);

        void delete_entry(const asset_browser_entry& entry);

        bool is_selected(const asset_browser_entry* other) const;
        void replace_selection(const asset_browser_entry* newSelection);

        void move_asset_to_directory(const uuid assetId, cstring_view directory);
        void move_directory_to_directory(cstring_view src, cstring_view dst);
    };

    asset_browser::asset_browser() = default;
    asset_browser::~asset_browser() = default;

    void asset_browser::init(const window_update_context& ctx)
    {
        m_impl = allocate_unique<impl>();

        m_impl->registry = ctx.services.find<asset_registry>();
        OBLO_ASSERT(m_impl->registry);

        m_impl->assetEditors = ctx.services.find<asset_editor_manager>();
        OBLO_ASSERT(m_impl->assetEditors);

        m_impl->shell = ctx.services.find<ui_shell>();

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
        m_impl->populate_type_filters();
    }

    bool asset_browser::update(const window_update_context& ctx)
    {
        bool open{true};

        if (!m_impl->shell)
        {
            return open;
        }

        if (m_impl->assetEditors)
        {
            if (const uuid revealId = m_impl->assetEditors->consume_reveal_artifact(); !revealId.is_nil())
            {
                m_impl->pendingRevealArtifactId = revealId;
            }
        }

        if (m_impl->shell->begin_panel("asset_browser"_hsv, "Asset Browser", &open, ui::dock_zone::bottom))
        {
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

            if (!m_impl->pendingRevealArtifactId.is_nil())
            {
                artifact_meta artMeta;
                if (m_impl->registry->find_artifact_by_id(m_impl->pendingRevealArtifactId, artMeta))
                {
                    string_builder assetDir;
                    if (m_impl->registry->get_asset_path(artMeta.assetId, assetDir))
                    {
                        assetDir.parent_path();
                        m_impl->currentAssetPath = assetDir;
                    }

                    m_impl->searchBuf[0] = '\0';
                    m_impl->searchLen = 0;
                    for (auto& f : m_impl->artifactTypeFilters)
                    {
                        f.selected = false;
                    }

                    buffered_array<uuid, 4> artIds;
                    const bool hasMultipleArtifacts =
                        m_impl->registry->find_asset_artifacts(artMeta.assetId, artIds) && artIds.size() > 1;

                    if (hasMultipleArtifacts)
                    {
                        m_impl->expandedAsset = artMeta.assetId;
                        m_impl->selectedEntryUuid = {};
                        m_impl->selectedArtifactUuid = artMeta.artifactId;
                        m_impl->pendingScrollTargetId = artMeta.artifactId;
                    }
                    else
                    {
                        m_impl->expandedAsset = {};
                        m_impl->selectedEntryUuid = artMeta.assetId;
                        m_impl->selectedArtifactUuid = {};
                        m_impl->pendingScrollTargetId = artMeta.assetId;
                    }
                }

                m_impl->pendingRevealArtifactId = {};
            }

            m_impl->draw_oblo_ui(ctx);
            m_impl->draw_modals();

            m_impl->shell->end_panel();
        }

        if (!open)
        {
            m_impl->shell->remove_panel("asset_browser"_hsv);
        }

        return open;
    }

    void asset_browser::impl::build_directory_tree(asset_source_entry& repo)
    {
        renameCtx.stop_renaming(*registry, false);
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
                const expected e = filesystem::walk(fileSystemPath,
                    [&currentPath, &dir, &queue, entryIdx](const filesystem::walk_entry& we)
                    {
                        if (we.is_directory())
                        {
                            currentPath.clear().append(dir.assetPath).append("/");
                            we.append_filename(currentPath);
                            queue.emplace_back(currentPath.as<string>(), entryIdx);
                        }

                        return filesystem::walk_result::walk;
                    });

                if (!e)
                {
                    log::error("Failed to access filesystem path: {}", fileSystemPath);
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
        string_builder fileNameBuf;

        const expected e = filesystem::walk(resolvedDirectory,
            [this, &abDir, &assetDir, &artifacts, &assetSourcePath, fileNameBuf](
                const filesystem::walk_entry& we) mutable
            {
                we.append_filename(fileNameBuf.clear());
                const string_view name = fileNameBuf.view();

                if (we.is_directory())
                {
                    auto& e = abDir.entries.emplace_back();
                    e.kind = asset_browser_entry_kind::directory;
                    e.assetPath.append(assetDir).append("/").append(name);
                    e.name.append(name);
                }
                else if (filesystem::extension(name) == AssetMetaExtension.c_str())
                {
                    const string_view stem = filesystem::stem(name);
                    auto& e = abDir.entries.emplace_back();
                    e.kind = asset_browser_entry_kind::asset;
                    e.assetPath.append(assetDir).append("/").append(stem);
                    e.name.append(stem);

                    uuid assetId;

                    if (!registry->find_asset_by_path(e.assetPath, assetId, e.meta))
                    {
                        OBLO_ASSERT(false);
                        abDir.entries.pop_back();
                        return filesystem::walk_result::walk;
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

                return filesystem::walk_result::walk;
            });

        if (!e)
        {
            log::error("Failed to access filesystem path: {}", resolvedDirectory);
        }

        return abDir;
    }

    void asset_browser::impl::draw_modals()
    {
        if (!requestedDelete.empty() && shell)
        {
            ui::context& uiCtx = shell->ui();
            const ui::layout_id modalId = uiCtx.make_id("ab_delete_modal");
            ui::open_popup(uiCtx, modalId);

            if (ui::begin_popup(uiCtx, modalId, {}, true))
            {
                string_builder builder;
                builder.format("Are you sure you want to delete \"{}\"?",
                    filesystem::filename(requestedDelete.as<cstring_view>()));

                ui::label(uiCtx, {}, builder.as<hashed_string_view>());

                {
                    auto row = ui::container_builder{}
                                   .direction(ui::layout_direction::left_to_right)
                                   .width(ui::fit_size())
                                   .height(ui::fit_size())
                                   .gap(8.f)
                                   .build(uiCtx.get_layout());

                    if (ui::button(uiCtx, uiCtx.make_id("del_yes"), "Yes"_hsv, {.width = ui::fixed_size(90.f)}))
                    {
                        string_builder fileSystemPath;

                        const bool resolved = requestedDeleteEntryKind == asset_browser_entry_kind::asset
                            ? registry->resolve_asset_meta_path(fileSystemPath, requestedDelete)
                            : registry->resolve_asset_path(fileSystemPath, requestedDelete);

                        if (!resolved || !filesystem::remove_all(fileSystemPath).value_or(false))
                        {
                            log::error("Failed to delete \"{}\"", requestedDelete);
                        }

                        ui::close_popup(uiCtx, modalId);
                        requestedDelete.clear();
                    }

                    if (ui::button(uiCtx, uiCtx.make_id("del_no"), "No"_hsv, {.width = ui::fixed_size(90.f)}))
                    {
                        requestedDelete.clear();
                        ui::close_popup(uiCtx, modalId);
                    }
                }

                ui::end_popup(uiCtx);
            }
        }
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
        return !selectedEntryUuid.is_nil() && other->meta.assetId == selectedEntryUuid;
    }

    void asset_browser::impl::replace_selection(const asset_browser_entry* newSelection)
    {
        selectedArtifactUuid = {};
        if (newSelection)
        {
            selectedEntryUuid = newSelection->meta.assetId;
        }
        else
        {
            selectedEntryUuid = {};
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
        return !activeRenamePath.empty();
    }

    bool rename_context::is_renaming(const asset_browser_entry* other) const
    {
        return other && !activeRenamePath.empty() && string_view{activeRenamePath} == other->assetPath.view();
    }

    void rename_context::start_renaming(const asset_registry& registry, const asset_browser_entry* other)
    {
        if (is_renaming())
        {
            stop_renaming(registry, false);
        }

        if (other)
        {
            activeRenamePath = other->assetPath.view();
            activeRenameKind = other->kind;
            init(other->name.view());
        }
        else
        {
            activeRenamePath.clear();
        }
    }

    void rename_context::stop_renaming(const asset_registry& registry, bool apply)
    {
        if (activeRenamePath.empty())
        {
            return;
        }

        if (apply)
        {
            string_builder newName{activeRenamePath};
            newName.parent_path().append_path(buffer);

            string_builder oldFsName;
            string_builder newFsName;

            if (activeRenameKind == asset_browser_entry_kind::asset)
            {
                registry.resolve_asset_meta_path(oldFsName, string_view{activeRenamePath});
                registry.resolve_asset_meta_path(newFsName, newName.view());
            }
            else
            {
                registry.resolve_asset_path(oldFsName, string_view{activeRenamePath});
                registry.resolve_asset_path(newFsName, newName.view());
            }

            if (!filesystem::rename(oldFsName, newFsName).value_or(false))
            {
                log::debug("Failed to rename \"{}\" to \"{}\"", activeRenamePath, newName);
            }
        }

        activeRenamePath.clear();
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

    void asset_browser::impl::populate_type_filters()
    {
        auto& mm = module_manager::get();

        deque<resource_type_descriptor> resourceTypes;

        for (auto* const provider : mm.find_services<resource_types_provider>())
        {
            resourceTypes.clear();
            provider->fetch_resource_types(resourceTypes);

            for (const auto& desc : resourceTypes)
            {
                bool exists = false;

                for (const auto& existing : artifactTypeFilters)
                {
                    if (existing.typeId == desc.typeUuid)
                    {
                        exists = true;
                        break;
                    }
                }

                if (!exists)
                {
                    artifactTypeFilters.push_back({
                        .typeId = desc.typeUuid,
                        .displayName = format_type_display_name(string_view{desc.typeId.name}),
                        .selected = false,
                    });
                }
            }
        }

        for (usize i = 1; i < artifactTypeFilters.size(); ++i)
        {
            for (usize j = i; j > 0 &&
                std::strcmp(artifactTypeFilters[j].displayName.c_str(),
                    artifactTypeFilters[j - 1].displayName.c_str()) < 0;
                --j)
            {
                std::swap(artifactTypeFilters[j], artifactTypeFilters[j - 1]);
            }
        }
    }

    void asset_browser::impl::draw_oblo_ui(const window_update_context& ctx)
    {
        if (!shell)
        {
            return;
        }

        ui::context& uiCtx = shell->ui();
        const ui::theme& t = uiCtx.get_theme();

        if (doubleClickTimer > 0.f)
        {
            doubleClickTimer = max(0.f, doubleClickTimer - uiCtx.dt_seconds());
            if (doubleClickTimer == 0.f)
            {
                lastClickedCard = {};
            }
        }

        if (!selectedEntryUuid.is_nil() && !renameCtx.is_renaming() && !uiCtx.want_capture_keyboard() &&
            uiCtx.key_pressed_this_frame(keyboard_key::f2))
        {
            auto& dir = get_or_build(currentAssetPath);

            for (auto& entry : dir.entries)
            {
                if (entry.meta.assetId == selectedEntryUuid)
                {
                    renameCtx.start_renaming(*registry, &entry);
                    renameLen = u32(std::strlen(renameCtx.buffer));
                    renameNeedsFocus = true;
                    break;
                }
            }
        }

        const bool hasTextFilter = searchLen > 0;
        u32 activeTypeFilterCount = 0;

        for (const auto& f : artifactTypeFilters)
        {
            if (f.selected)
            {
                ++activeTypeFilterCount;
            }
        }

        const bool hasTypeFilter = activeTypeFilterCount > 0;

        auto matchesSearch = [&](string_view name) -> bool
        { return !hasTextFilter || contains_icase(name, {searchBuf, searchLen}); };

        auto matchesArtifactType = [&](const uuid& artType) -> bool
        {
            if (!hasTypeFilter)
            {
                return true;
            }

            for (const auto& f : artifactTypeFilters)
            {
                if (f.selected && f.typeId == artType)
                {
                    return true;
                }
            }

            return false;
        };

        string_builder uuidSearchBuf;
        auto matchesUuid = [&](const uuid& id) -> bool
        {
            if (!hasTextFilter || id.is_nil())
            {
                return false;
            }

            uuidSearchBuf.clear().format("{}", id);
            return contains_icase(uuidSearchBuf.view(), {searchBuf, searchLen});
        };

        auto matchesArtifact = [&](const artifact_meta& art) -> bool
        {
            if (!matchesArtifactType(art.type))
            {
                return false;
            }

            if (hasTextFilter)
            {
                const string_view artName = art.name.empty() ? string_view{"Unnamed"} : string_view{art.name};
                if (!matchesSearch(artName) && !matchesUuid(art.artifactId))
                {
                    return false;
                }
            }

            return true;
        };

        {
            auto root = ui::panel(uiCtx,
                uiCtx.make_id("ab_root"),
                {
                    .backgroundColor = t.panelBg,
                    .cornerRadius = 0.f,
                    .padding = {6.f, 6.f, 6.f, 6.f},
                    .direction = ui::layout_direction::left_to_right,
                    .gap = 8.f,
                    .width = ui::percent_size(1.f),
                    .height = ui::percent_size(1.f),
                });

            // Left Sidebar: Directory Tree
            {
                auto treeScroll = ui::scroll_area(uiCtx,
                    uiCtx.make_id("ab_tree"),
                    {
                        .width = ui::fixed_size(220.f),
                        .height = ui::percent_size(1.f),
                    });

                auto drawDirNode = [&](auto&& self, u32 repoIdx, u32 dirIdx) -> void
                {
                    const auto& repo = assetRepositories[repoIdx];
                    const auto& dir = repo.directoryTree[dirIdx];

                    const bool selected = currentAssetPath.view() == dir.assetPath.view();

                    const string_view display = dir.assetPath.view();
                    const usize slash = display.find_last_of('/');
                    string_view leafName = (slash != string_view::npos && slash + 1 < display.size())
                        ? display.substr(slash + 1)
                        : display;

                    if (dirIdx == 0 && leafName.starts_with(asset_path_prefix))
                    {
                        leafName.remove_prefix(asset_path_prefix.size());
                    }

                    const ui::layout_id id = uiCtx.make_id(dirIdx);
                    const bool isLeaf = dir.firstChild == dir.lastChild;

                    const bool open = ui::tree_node(uiCtx,
                        id,
                        hashed_string_view{leafName},
                        {.leaf = isLeaf, .selected = selected, .defaultOpen = dirIdx == 0});

                    if (uiCtx.was_clicked(id))
                    {
                        currentAssetPath = dir.assetPath;
                        replace_selection(nullptr);
                    }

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
                            move_directory_to_directory(cstring_view{reinterpret_cast<const char*>(data.data())},
                                dir.assetPath);
                        }
                    }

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

                        ui::tree_pop(uiCtx);
                    }
                };

                for (u32 r = 0; r < u32(assetRepositories.size()); ++r)
                {
                    uiCtx.push_id(r);
                    drawDirNode(drawDirNode, r, 0);
                    uiCtx.pop_id();
                }
            }

            // Right Main Area: Toolbar + Card Grid
            {
                auto rightPane = ui::panel(uiCtx,
                    uiCtx.make_id("ab_right"),
                    {
                        .backgroundColor = {0.f, 0.f, 0.f, 0.f},
                        .padding = {0.f, 0.f, 0.f, 0.f},
                        .direction = ui::layout_direction::top_to_bottom,
                        .gap = 6.f,
                        .width = ui::fill_size(),
                        .height = ui::percent_size(1.f),
                    });

                // Top Toolbar: Breadcrumb + Search
                {
                    auto toolbar = ui::panel(uiCtx,
                        uiCtx.make_id("ab_toolbar"),
                        {
                            .backgroundColor = t.panelBg,
                            .cornerRadius = 4.f,
                            .padding = {8.f, 8.f, 4.f, 4.f},
                            .direction = ui::layout_direction::left_to_right,
                            .gap = 10.f,
                            .width = ui::percent_size(1.f),
                            .height = ui::fit_size(),
                            .alignment = ui::alignment::center_left(),
                        });

                    ui::filter_input(uiCtx,
                        uiCtx.make_id("ab_search"),
                        searchBuf,
                        searchLen,
                        u32(array_size(searchBuf) - 1),
                        "Filter assets..."_hsv,
                        {.width = ui::fixed_size(200.f)});

                    if (!artifactTypeFilters.empty())
                    {
                        const ui::layout_id typeFilterBtnId = uiCtx.make_id("ab_type_filter_btn");
                        const ui::layout_id typeFilterPopupId = uiCtx.make_id("ab_type_filter_popup");

                        ui::button_style btnStyle{};
                        btnStyle.width = ui::fit_size();
                        if (hasTypeFilter)
                        {
                            btnStyle.idleColor = {t.accent.r, t.accent.g, t.accent.b, 0.35f};
                            btnStyle.hoverColor = {t.accent.r, t.accent.g, t.accent.b, 0.50f};
                            btnStyle.activeColor = {t.accent.r, t.accent.g, t.accent.b, 0.65f};
                        }

                        if (ui::button(uiCtx, typeFilterBtnId, hashed_string_view{ICON_FA_FILTER}, btnStyle))
                        {
                            ui::open_popup(uiCtx, typeFilterPopupId);
                        }

                        ui::tooltip(uiCtx, typeFilterBtnId, "Filter by type"_hsv);

                        if (ui::begin_popup_anchored(uiCtx, typeFilterPopupId, typeFilterBtnId))
                        {
                            {
                                const ui::id_scope typeFilterScope{uiCtx, "type_filter"};

                                for (u32 i = 0; i < u32(artifactTypeFilters.size()); ++i)
                                {
                                    auto& f = artifactTypeFilters[i];
                                    ui::checkbox(uiCtx,
                                        uiCtx.make_id(i),
                                        f.selected,
                                        hashed_string_view{string_view{f.displayName}});
                                }
                            }

                            ui::separator(uiCtx);

                            ui::button_style clearStyle{};
                            clearStyle.width = ui::percent_size(1.f);
                            if (!hasTypeFilter)
                            {
                                clearStyle.textColor = t.textDisabled;
                            }

                            if (ui::button(uiCtx,
                                    uiCtx.make_id("clear_type_filters"),
                                    "Clear Filters"_hsv,
                                    clearStyle) &&
                                hasTypeFilter)
                            {
                                for (auto& f : artifactTypeFilters)
                                {
                                    f.selected = false;
                                }
                            }

                            ui::end_popup(uiCtx);
                        }
                    }

                    {
                        auto crumbs = ui::container_builder{}
                                          .direction(ui::layout_direction::left_to_right)
                                          .width(ui::fit_size())
                                          .height(ui::fit_size())
                                          .gap(2.f)
                                          .align_y(ui::alignment_y::center)
                                          .build(uiCtx.get_layout());

                        const string_view fullPath = currentAssetPath.view();
                        usize pos = 0;
                        u32 segIdx = 0;
                        string_builder clickedPath;

                        const h32 chevronRight = uiCtx.get_builtin_icons().chevronRight;

                        while (pos < fullPath.size())
                        {
                            while (pos < fullPath.size() && (fullPath[pos] == '/' || fullPath[pos] == '\\'))
                            {
                                ++pos;
                            }
                            if (pos >= fullPath.size())
                            {
                                break;
                            }

                            usize end = pos;
                            while (end < fullPath.size() && fullPath[end] != '/' && fullPath[end] != '\\')
                            {
                                ++end;
                            }

                            const string_view seg = fullPath.substr(pos, end - pos);
                            const bool isLast = (end >= fullPath.size());

                            ui::id_scope segScope{uiCtx, segIdx};

                            if (segIdx > 0)
                            {
                                ui::add_icon(uiCtx.get_layout(),
                                    {
                                        .icon = chevronRight,
                                        .color = t.textDisabled,
                                        .size = 12.f,
                                        .halfSize = 3.f,
                                        .thickness = 1.3f,
                                    });
                            }

                            string_view displaySeg = seg;
                            if (segIdx == 0 && !displaySeg.empty() && displaySeg[0] == '$')
                            {
                                displaySeg.remove_prefix(1);
                            }

                            const ui::layout_id segId = uiCtx.make_id("crumb");
                            const bool hov = uiCtx.is_hovered(segId);

                            {
                                auto btn = ui::container_builder{}
                                               .id(segId)
                                               .width(ui::fit_size())
                                               .height(ui::fit_size())
                                               .background_color(hov ? ui::color{1.f, 1.f, 1.f, 0.06f}
                                                                     : ui::color{0.f, 0.f, 0.f, 0.f})
                                               .corner_radius(5.f)
                                               .padding({6.f, 6.f, 2.f, 2.f})
                                               .build(uiCtx.get_layout());

                                ui::label(uiCtx,
                                    {},
                                    hashed_string_view{displaySeg},
                                    {
                                        .textColor = (isLast || hov) ? t.text : t.textDisabled,
                                        .padding = {0.f, 0.f, 0.f, 0.f},
                                    });
                            }

                            if (!isLast && uiCtx.was_clicked(segId))
                            {
                                clickedPath.assign(fullPath.substr(0, end));
                            }

                            pos = end;
                            ++segIdx;
                        }

                        if (!clickedPath.empty())
                        {
                            currentAssetPath.assign(clickedPath.view());
                        }
                    }
                }

                // Asset Card Grid
                {
                    const ui::layout_id gridScrollId = uiCtx.make_id("ab_grid");
                    auto gridScroll = ui::scroll_area(uiCtx,
                        gridScrollId,
                        {.width = ui::percent_size(1.f), .height = ui::fill_size()});

                    constexpr f32 cardW = g_editorTheme.cardWidth;
                    constexpr f32 cardH = g_editorTheme.cardHeight;
                    constexpr f32 cardGap = g_editorTheme.cardGap;
                    ui::rect gridRect{};
                    const f32 panelRight = shell->current_panel_rect().max().x;
                    const f32 availW = uiCtx.get_last_frame_rect(gridScrollId, gridRect)
                        ? max(min(gridRect.width, panelRight - gridRect.x) - 28.f, cardW)
                        : 600.f;

                    if (uiCtx.begin_drag_drop_target(gridScrollId))
                    {
                        if (const auto data = uiCtx.accept_drag_drop_payload(g_PayloadAsset);
                            !data.empty() && data.size() >= sizeof(uuid))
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
                    const u32 cols = max(1u, u32(availW / (cardW + cardGap)));

                    auto& dir = get_or_build(currentAssetPath);
                    string_builder navigateTarget;
                    uuid openAssetId{};
                    uuid openAssetType{};
                    uuid openResourceId{};
                    uuid openResourceType{};

                    u32 col = 0;
                    bool rowOpen = false;
                    u32 entryIdx = 0;

                    for (const auto& entry : dir.entries)
                    {
                        ++entryIdx;
                        const bool isDir = entry.kind == asset_browser_entry_kind::directory;
                        const bool isExpanded = !isDir && expandedAsset == entry.meta.assetId;

                        if (isDir)
                        {
                            if (!matchesSearch(entry.name.view()))
                            {
                                continue;
                            }
                        }
                        else
                        {
                            const bool assetNameMatches =
                                matchesSearch(entry.name.view()) || matchesUuid(entry.meta.assetId);
                            bool assetTypeMatches = !hasTypeFilter;

                            if (hasTypeFilter)
                            {
                                for (const auto& art : entry.artifacts)
                                {
                                    if (matchesArtifactType(art.type))
                                    {
                                        assetTypeMatches = true;
                                        break;
                                    }
                                }
                            }

                            const bool assetMatches = assetNameMatches && assetTypeMatches;

                            bool hasMatchingArtifact = false;

                            for (const auto& art : entry.artifacts)
                            {
                                if (matchesArtifact(art))
                                {
                                    hasMatchingArtifact = true;
                                    break;
                                }
                            }

                            if (!assetMatches && !hasMatchingArtifact)
                            {
                                continue;
                            }
                        }

                        if (!rowOpen)
                        {
                            ui::begin_container(uiCtx.get_layout(),
                                {
                                    .direction = ui::layout_direction::left_to_right,
                                    .width = ui::percent_size(1.f),
                                    .height = ui::fit_size(),
                                    .childGap = cardGap,
                                    .padding = {2.f, 2.f, 2.f, 2.f},
                                });
                            rowOpen = true;
                        }

                        const ui::id_scope cardScope{uiCtx, "card"};
                        const ui::layout_id cardId = uiCtx.make_id(entryIdx);

                        if (pendingSelectionAssetId != uuid{} && entry.meta.assetId == pendingSelectionAssetId)
                        {
                            replace_selection(&entry);
                            pendingSelectionAssetId = {};
                        }

                        if (!pendingScrollTargetId.is_nil() && !isDir && entry.meta.assetId == pendingScrollTargetId)
                        {
                            if (ui::scroll_to_id(uiCtx, gridScrollId, cardId))
                            {
                                pendingScrollTargetId = {};
                            }
                        }

                        const bool selected = is_selected(&entry);
                        const bool hovered = uiCtx.is_hovered(cardId);
                        const ui::color accentCol =
                            isDir ? g_DirectoryColor : g_Colors[entry.assetColorIdx % array_size(g_Colors)];

                        {
                            auto card = ui::container_builder{}
                                            .id(cardId)
                                            .direction(ui::layout_direction::top_to_bottom)
                                            .width(ui::fixed_size(cardW))
                                            .height(ui::fixed_size(cardH))
                                            .background_color(
                                                selected ? t.frameBgActive : (hovered ? t.frameBgHovered : t.frameBg))
                                            .corner_radius(6.f)
                                            .border_color(selected ? t.accent : t.border)
                                            .border_width(selected ? 2.f : 1.f)
                                            .padding({8.f, 8.f, 10.f, 8.f})
                                            .align(ui::alignment::center())
                                            .clip_children(true)
                                            .build(uiCtx.get_layout());

                            // Stylized vector icon (folder or asset badge)
                            if (isDir)
                            {
                                auto iconBox = ui::container_builder{}
                                                   .direction(ui::layout_direction::top_to_bottom)
                                                   .width(ui::fixed_size(44.f))
                                                   .height(ui::fixed_size(36.f))
                                                   .build(uiCtx.get_layout());

                                {
                                    auto tab = ui::container_builder{}
                                                   .width(ui::fixed_size(20.f))
                                                   .height(ui::fixed_size(7.f))
                                                   .background_color(accentCol)
                                                   .corner_radius({3.f, 3.f, 0.f, 0.f})
                                                   .build(uiCtx.get_layout());
                                }
                                {
                                    auto body = ui::container_builder{}
                                                    .width(ui::fixed_size(44.f))
                                                    .height(ui::fixed_size(27.f))
                                                    .background_color(accentCol)
                                                    .corner_radius({0.f, 4.f, 4.f, 4.f})
                                                    .build(uiCtx.get_layout());
                                }
                            }
                            else
                            {
                                auto iconBox = ui::container_builder{}
                                                   .direction(ui::layout_direction::top_to_bottom)
                                                   .width(ui::fixed_size(34.f))
                                                   .height(ui::fixed_size(40.f))
                                                   .background_color({0.18f, 0.20f, 0.25f, 1.f})
                                                   .corner_radius(4.f)
                                                   .border_color(accentCol)
                                                   .border_width(1.5f)
                                                   .padding({4.f, 4.f, 4.f, 4.f})
                                                   .build(uiCtx.get_layout());

                                auto strip = ui::container_builder{}
                                                 .width(ui::percent_size(1.f))
                                                 .height(ui::fixed_size(4.f))
                                                 .background_color(accentCol)
                                                 .corner_radius(2.f)
                                                 .build(uiCtx.get_layout());
                            }

                            string_builder displayName;
                            const string_view fullName = entry.name.view();
                            const f32 maxLabelW = cardW - 18.f;
                            const auto curFont = uiCtx.get_current_font();
                            if (ui::measure_text_width(uiCtx.get_layout(),
                                    entry.name.c_str(),
                                    curFont.font,
                                    curFont.fontSize) > maxLabelW)
                            {
                                string_builder probe;
                                usize bestLen = 0;
                                for (usize len = 1; len <= fullName.size(); ++len)
                                {
                                    probe.clear().append(fullName.substr(0, len)).append("...");
                                    if (ui::measure_text_width(uiCtx.get_layout(),
                                            probe.c_str(),
                                            curFont.font,
                                            curFont.fontSize) <= maxLabelW)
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
                                ui::id_scope renameScope{uiCtx, entryIdx};
                                const ui::layout_id renameId = uiCtx.make_id("rename");
                                if (renameNeedsFocus)
                                {
                                    uiCtx.focus_text_input(renameId, true);
                                    renameNeedsFocus = false;
                                }

                                ui::text_input(uiCtx,
                                    renameId,
                                    renameCtx.buffer,
                                    renameLen,
                                    u32(array_size(renameCtx.buffer) - 1),
                                    {},
                                    // Centered so the text stays where the (centered) label was when
                                    // entering rename mode.
                                    {.width = ui::percent_size(1.f), .centerText = true});
                                renameCtx.buffer[renameLen] = '\0';

                                if (uiCtx.key_pressed_this_frame(keyboard_key::enter))
                                {
                                    renameCtx.stop_renaming(*registry, true);
                                }
                                else if (uiCtx.key_pressed_this_frame(keyboard_key::escape) ||
                                    !uiCtx.is_text_input_focused(renameId))
                                {
                                    renameCtx.stop_renaming(*registry, false);
                                }
                            }
                            else
                            {
                                ui::label(uiCtx,
                                    {},
                                    displayName.as<hashed_string_view>(),
                                    {.textColor = t.text, .padding = {0.f, 0.f, 8.f, 0.f}});
                            }

                            if (!isDir)
                            {
                                const ui::id_scope badgeScope{uiCtx, entryIdx};
                                const ui::layout_id badgeId = uiCtx.make_id("artifact_badge");
                                const bool isExpanded = (expandedAsset == entry.meta.assetId);
                                const bool hovBadge = uiCtx.is_hovered(badgeId);
                                const ui::color fg = (isExpanded || hovBadge) ? t.text : t.textDisabled;

                                string_builder countStr;
                                countStr.format("{}", entry.artifacts.size());

                                {
                                    auto badge =
                                        ui::container_builder{}
                                            .id(badgeId)
                                            .direction(ui::layout_direction::left_to_right)
                                            .width(ui::fit_size(24.f, 0.f))
                                            .height(ui::fixed_size(15.f))
                                            .padding({4.f, 4.f, 0.f, 0.f})
                                            .gap(2.f)
                                            .align(ui::alignment::center())
                                            .background_color(isExpanded
                                                    ? ui::color{t.accent.r, t.accent.g, t.accent.b, 0.25f}
                                                    : (hovBadge
                                                              ? ui::color{1.f, 1.f, 1.f, g_editorTheme.subtleTintAlpha}
                                                              : g_editorTheme.badgeBg))
                                            .corner_radius(g_editorTheme.smallCornerRadius)
                                            .floating({
                                                .anchorPoint = ui::alignment::top_right(),
                                                .selfPoint = ui::alignment::top_right(),
                                                .offset = {-4.f, 4.f},
                                            })
                                            .build(uiCtx.get_layout());

                                    ui::add_icon(uiCtx.get_layout(),
                                        {
                                            .icon = isExpanded ? uiCtx.get_builtin_icons().chevronDown
                                                               : uiCtx.get_builtin_icons().chevronRight,
                                            .color = fg,
                                            .size = 8.f,
                                            .halfSize = 2.5f,
                                            .thickness = 1.3f,
                                        });

                                    ui::label(uiCtx,
                                        {},
                                        countStr.as<hashed_string_view>(),
                                        {
                                            .textColor = fg,
                                            .padding = {},
                                            .fontSize = 11,
                                        });
                                }

                                if (uiCtx.was_clicked(badgeId))
                                {
                                    expandedAsset = isExpanded ? uuid{} : entry.meta.assetId;
                                    replace_selection(&entry);
                                }
                            }
                        }

                        ui::tooltip(uiCtx, cardId, entry.name.as<hashed_string_view>());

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
                                else if (const auto dirData = uiCtx.accept_drag_drop_payload(g_PayloadAssetDir);
                                    !dirData.empty())
                                {
                                    move_directory_to_directory(
                                        cstring_view{reinterpret_cast<const char*>(dirData.data())},
                                        entry.assetPath);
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
                            uiCtx.set_drag_drop_payload(g_PayloadAsset,
                                {reinterpret_cast<const byte*>(&assetId), sizeof(uuid)});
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
                                else if (!entry.meta.nativeAssetType.is_nil())
                                {
                                    openAssetId = entry.meta.assetId;
                                    openAssetType = entry.meta.nativeAssetType;
                                }
                                else if (entry.artifacts.size() == 1)
                                {
                                    openResourceId = entry.artifacts[0].artifactId;
                                    openResourceType = entry.artifacts[0].type;
                                }
                            }
                            else
                            {
                                replace_selection(&entry);
                                lastClickedCard = cardId;
                                doubleClickTimer = t.doubleClickSeconds;
                            }
                        }

                        if (uiCtx.right_pressed_id() == cardId)
                        {
                            contextMenuKind = context_menu_kind::entry;
                            contextMenuEntry = h32<asset_browser_entry>{entryIdx};
                            contextMenuArtifactId = {};
                            contextMenuPos = uiCtx.mouse_click_position(mouse_key::right);
                            replace_selection(&entry);
                        }

                        ++col;
                        if (col >= cols)
                        {
                            ui::end_container(uiCtx.get_layout());
                            rowOpen = false;
                            col = 0;
                        }

                        if (isExpanded)
                        {
                            for (const auto& art : entry.artifacts)
                            {
                                if (!matchesArtifact(art))
                                {
                                    continue;
                                }

                                if (!rowOpen)
                                {
                                    ui::begin_container(uiCtx.get_layout(),
                                        {
                                            .direction = ui::layout_direction::left_to_right,
                                            .width = ui::percent_size(1.f),
                                            .height = ui::fit_size(),
                                            .childGap = cardGap,
                                        });
                                    rowOpen = true;
                                }

                                ui::id_scope artScope{uiCtx, hash_all<hash>(art.artifactId)};
                                const ui::layout_id artCardId = uiCtx.make_id("card");
                                const bool artHov = uiCtx.is_hovered(artCardId);
                                const bool artSelected =
                                    !selectedArtifactUuid.is_nil() && selectedArtifactUuid == art.artifactId;

                                if (!pendingScrollTargetId.is_nil() && art.artifactId == pendingScrollTargetId)
                                {
                                    if (ui::scroll_to_id(uiCtx, gridScrollId, artCardId))
                                    {
                                        pendingScrollTargetId = {};
                                    }
                                }
                                const ui::color artAccent = g_Colors[hash_all<hash>(art.type) % array_size(g_Colors)];
                                const string_view artName =
                                    art.name.empty() ? string_view{"Unnamed"} : string_view{art.name};

                                {
                                    auto artCard =
                                        ui::container_builder{}
                                            .id(artCardId)
                                            .direction(ui::layout_direction::top_to_bottom)
                                            .width(ui::fixed_size(cardW))
                                            .height(ui::fixed_size(cardH))
                                            .background_color(artSelected ? t.frameBgActive
                                                                          : (artHov ? t.frameBgHovered : t.windowBg))
                                            .border_color((artSelected || artHov) ? t.accent : t.border)
                                            .border_width(artSelected ? 2.f : 1.f)
                                            .corner_radius(t.cornerRadius)
                                            .padding({8.f, 8.f, 10.f, 8.f})
                                            .align(ui::alignment::center())
                                            .clip_children(true)
                                            .build(uiCtx.get_layout());

                                    ui::rect artRect{};
                                    if (uiCtx.get_last_frame_rect(artCardId, artRect))
                                    {
                                        ui::draw_command bar{};
                                        bar.kind = ui::draw_command_kind::rect;
                                        bar.fill = artAccent;
                                        bar.rect = {
                                            .bounds = {artRect.x + 1.f,
                                                artRect.y + 6.f,
                                                2.5f,
                                                max(0.f, artRect.height - 12.f)},
                                            .cornerRadius = vec4::splat(1.f),
                                        };
                                        uiCtx.add_draw_command(bar);
                                    }

                                    {
                                        auto iconBox = ui::container_builder{}
                                                           .direction(ui::layout_direction::top_to_bottom)
                                                           .width(ui::fixed_size(34.f))
                                                           .height(ui::fixed_size(40.f))
                                                           .background_color({artAccent.r,
                                                               artAccent.g,
                                                               artAccent.b,
                                                               g_editorTheme.subtleTintAlpha})
                                                           .border_color(artAccent)
                                                           .border_width(1.5f)
                                                           .corner_radius(4.f)
                                                           .padding({4.f, 4.f, 4.f, 4.f})
                                                           .build(uiCtx.get_layout());

                                        auto strip = ui::container_builder{}
                                                         .width(ui::percent_size(1.f))
                                                         .height(ui::fixed_size(4.f))
                                                         .background_color(artAccent)
                                                         .corner_radius(2.f)
                                                         .build(uiCtx.get_layout());
                                    }

                                    ui::label(uiCtx,
                                        uiCtx.make_id("label"),
                                        hashed_string_view{artName},
                                        {
                                            .textColor = t.text,
                                            .padding = {0.f, 0.f, 8.f, 0.f},
                                            .width = ui::fixed_size(cardW - 20.f),
                                            .ellipsis = true,
                                        });
                                }

                                ui::tooltip(uiCtx, artCardId, hashed_string_view{artName});

                                if (uiCtx.begin_drag_drop_source(artCardId))
                                {
                                    uiCtx.set_drag_drop_payload(g_PayloadAsset, as_bytes(span{&art.artifactId, 1}));
                                }

                                if (uiCtx.was_clicked(artCardId))
                                {
                                    selectedEntryUuid = {};
                                    selectedArtifactUuid = art.artifactId;
                                }

                                if (uiCtx.was_double_clicked(artCardId))
                                {
                                    openResourceId = art.artifactId;
                                    openResourceType = art.type;
                                }

                                if (uiCtx.right_pressed_id() == artCardId)
                                {
                                    contextMenuKind = context_menu_kind::artifact;
                                    contextMenuEntry = {};
                                    contextMenuArtifactId = art.artifactId;
                                    contextMenuPos = uiCtx.mouse_click_position(mouse_key::right);
                                    selectedEntryUuid = {};
                                    selectedArtifactUuid = art.artifactId;
                                }

                                ++col;
                                if (col >= cols)
                                {
                                    ui::end_container(uiCtx.get_layout());
                                    rowOpen = false;
                                    col = 0;
                                }
                            }
                        }
                    }

                    if (rowOpen)
                    {
                        ui::end_container(uiCtx.get_layout());
                    }

                    if (!navigateTarget.empty())
                    {
                        currentAssetPath = navigateTarget;
                        replace_selection(nullptr);
                    }
                    else if (!openAssetId.is_nil())
                    {
                        const auto res = assetEditors->open_asset(ctx.windowManager, openAssetId, openAssetType);
                        if (!res && res.error() != asset_editor_manager::open_error::already_open)
                        {
                            log::error("Failed to open asset editor for asset {}", openAssetId);
                        }
                    }
                    else if (!openResourceId.is_nil())
                    {
                        const auto res =
                            assetEditors->open_resource(ctx.windowManager, openResourceId, openResourceType);
                        if (!res && res.error() != asset_editor_manager::open_error::already_open)
                        {
                            log::error("Failed to open resource viewer for resource {}", openResourceId);
                        }
                    }

                    if (uiCtx.right_pressed_id() == gridScrollId)
                    {
                        contextMenuKind = context_menu_kind::grid;
                        contextMenuEntry = {};
                        contextMenuArtifactId = {};
                        contextMenuPos = uiCtx.mouse_click_position(mouse_key::right);
                    }

                    {
                        const ui::layout_id ctxMenuId = uiCtx.make_id("ab_ctx_menu");

                        if (contextMenuKind != context_menu_kind::none)
                        {
                            ui::open_popup(uiCtx, ctxMenuId);
                        }

                        if (contextMenuKind == context_menu_kind::entry && contextMenuEntry &&
                            contextMenuEntry.value - 1 < dir.entries.size())
                        {
                            auto& entry = dir.entries[contextMenuEntry.value - 1];
                            const bool isDir = entry.kind == asset_browser_entry_kind::directory;

                            if (ui::begin_popup(uiCtx, ctxMenuId, contextMenuPos))
                            {
                                if (ui::menu_item(uiCtx, uiCtx.make_id("ctx_rename"), "Rename"_hsv))
                                {
                                    renameCtx.start_renaming(*registry, &entry);
                                    renameLen = u32(std::strlen(renameCtx.buffer));
                                    renameNeedsFocus = true;
                                    ui::close_popup(uiCtx, ctxMenuId);
                                }

                                if (ui::menu_item(uiCtx, uiCtx.make_id("ctx_delete"), "Delete"_hsv))
                                {
                                    delete_entry(entry);
                                    ui::close_popup(uiCtx, ctxMenuId);
                                }

                                if (!isDir)
                                {
                                    if (ui::menu_item(uiCtx, uiCtx.make_id("ctx_reimport"), "Reimport"_hsv))
                                    {
                                        if (!registry->process(entry.meta.assetId))
                                        {
                                            log::error("Failed to reimport {}", entry.meta.assetId);
                                        }

                                        ui::close_popup(uiCtx, ctxMenuId);
                                    }

                                    if (ui::menu_item(uiCtx, uiCtx.make_id("ctx_uuid"), "Copy UUID"_hsv))
                                    {
                                        string_builder idStr;
                                        idStr.format("{}", entry.meta.assetId);
                                        uiCtx.set_clipboard_text(idStr.view());

                                        ui::close_popup(uiCtx, ctxMenuId);
                                    }

                                    if (ui::menu_item(uiCtx, uiCtx.make_id("ctx_src"), "Open Source in Explorer"_hsv))
                                    {
                                        string_builder sourcePath;

                                        if (registry->get_source_directory(entry.meta.assetId, sourcePath))
                                        {
                                            platform::open_folder(sourcePath.view());
                                        }

                                        ui::close_popup(uiCtx, ctxMenuId);
                                    }
                                }
                                else
                                {
                                    if (ui::menu_item(uiCtx, uiCtx.make_id("ctx_explore"), "Open in Explorer"_hsv))
                                    {
                                        string_builder fileSystemPath;
                                        registry->resolve_asset_path(fileSystemPath, entry.assetPath.view());
                                        platform::open_folder(fileSystemPath.view());
                                        ui::close_popup(uiCtx, ctxMenuId);
                                    }
                                }

                                ui::end_popup(uiCtx);
                            }
                        }
                        else if (contextMenuKind == context_menu_kind::grid)
                        {
                            if (ui::begin_popup(uiCtx, ctxMenuId, contextMenuPos))
                            {
                                if (ui::menu_item(uiCtx, uiCtx.make_id("ctx_import"), "Import..."_hsv))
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

                                    ui::close_popup(uiCtx, ctxMenuId);
                                }

                                if (ui::begin_menu(uiCtx,
                                        uiCtx.make_id("ctx_new"),
                                        "New"_hsv,
                                        ui::menu_placement::right))
                                {
                                    if (ui::menu_item(uiCtx, uiCtx.make_id("ctx_newfolder"), "Folder"_hsv))
                                    {
                                        string_builder directory;
                                        registry->resolve_asset_path(directory, currentAssetPath.view());
                                        directory.append_path("New Folder");
                                        find_first_available(directory, "");

                                        if (!filesystem::create_directories(directory))
                                        {
                                            log::error("Failed to create new directory \"{}\"", directory);
                                        }

                                        ui::close_popup(uiCtx, ctxMenuId);
                                    }

                                    u32 newItemIdx = 0;

                                    for (const auto& item : createMenu)
                                    {
                                        if (ui::menu_item(uiCtx,
                                                uiCtx.make_id(newItemIdx++),
                                                hashed_string_view{item.name}))
                                        {
                                            string_builder available;
                                            registry->resolve_asset_path(available, currentAssetPath.view());
                                            available.append_path("New ").append(item.name);
                                            find_first_available(available, AssetMetaExtension);

                                            const auto* desc = registry->find_native_asset_type(item.assetTypeId);
                                            OBLO_ASSERT(desc);

                                            const auto r = registry->create_asset(desc->create(desc->userdata),
                                                currentAssetPath.view(),
                                                filesystem::stem(filesystem::filename(available.view())));

                                            if (!r)
                                            {
                                                log::error("Failed to create new asset \"{}\"", item.name);
                                            }
                                            else
                                            {
                                                // Select the freshly created asset once it shows up in the grid.
                                                pendingSelectionAssetId = *r;
                                            }

                                            ui::close_popup(uiCtx, ctxMenuId);
                                        }
                                    }

                                    ui::end_menu(uiCtx);
                                }

                                if (ui::menu_item(uiCtx, uiCtx.make_id("ctx_explore2"), "Open in Explorer"_hsv))
                                {
                                    string_builder fileSystemPath;
                                    registry->resolve_asset_path(fileSystemPath, currentAssetPath.view());
                                    platform::open_folder(fileSystemPath.view());
                                    ui::close_popup(uiCtx, ctxMenuId);
                                }

                                ui::end_popup(uiCtx);
                            }
                        }
                        else if (contextMenuKind == context_menu_kind::artifact && !contextMenuArtifactId.is_nil())
                        {
                            if (ui::begin_popup(uiCtx, ctxMenuId, contextMenuPos))
                            {
                                if (ui::menu_item(uiCtx, uiCtx.make_id("ctx_uuid"), "Copy UUID"_hsv))
                                {
                                    string_builder idStr;
                                    idStr.format("{}", contextMenuArtifactId);
                                    uiCtx.set_clipboard_text(idStr.view());

                                    ui::close_popup(uiCtx, ctxMenuId);
                                }

                                if (ui::menu_item(uiCtx,
                                        uiCtx.make_id("ctx_art"),
                                        "Open Artifact Directory in Explorer"_hsv))
                                {
                                    string_builder artifactPath;

                                    if (registry->get_artifact_path(contextMenuArtifactId, artifactPath))
                                    {
                                        artifactPath.parent_path();
                                        platform::open_folder(artifactPath.view());
                                    }

                                    ui::close_popup(uiCtx, ctxMenuId);
                                }

                                ui::end_popup(uiCtx);
                            }
                        }

                        if (!uiCtx.is_popup_open(ctxMenuId))
                        {
                            contextMenuKind = context_menu_kind::none;
                            contextMenuEntry = {};
                            contextMenuArtifactId = {};
                        }
                    }
                }
            }
        }
    }
}