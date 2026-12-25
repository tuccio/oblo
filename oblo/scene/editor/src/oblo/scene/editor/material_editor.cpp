#include <oblo/scene/editor/material_editor.hpp>

#include <oblo/asset/any_asset.hpp>
#include <oblo/asset/asset_meta.hpp>
#include <oblo/asset/asset_registry.hpp>
#include <oblo/core/array_size.hpp>
#include <oblo/core/formatters/uuid_formatter.hpp>
#include <oblo/core/service_registry.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/core/struct_apply.hpp>
#include <oblo/core/unordered_set.hpp>
#include <oblo/editor/service_context.hpp>
#include <oblo/editor/services/incremental_id_pool.hpp>
#include <oblo/editor/services/undo_stack.hpp>
#include <oblo/editor/ui/artifact_picker.hpp>
#include <oblo/editor/ui/property_table.hpp>
#include <oblo/editor/ui/ui_shell.hpp>
#include <oblo/editor/window_manager.hpp>
#include <oblo/editor/window_update_context.hpp>
#include <oblo/log/log.hpp>
#include <oblo/math/vec2.hpp>
#include <oblo/math/vec3.hpp>
#include <oblo/math/vec4.hpp>
#include <oblo/properties/property_kind.hpp>
#include <oblo/properties/serialization/data_document.hpp>
#include <oblo/resource/resource_ptr.hpp>
#include <oblo/resource/resource_ref.hpp>
#include <oblo/resource/resource_registry.hpp>
#include <oblo/scene/assets/traits.hpp>
#include <oblo/scene/resources/material.hpp>
#include <oblo/scene/resources/pbr_properties.hpp>
#include <oblo/scene/resources/traits.hpp>

#include <IconsFontAwesome6.h>

namespace oblo::editor
{
    class material_editor_window final
    {
    public:
        material_editor_window(asset_registry& assetRegistry, uuid assetId);
        material_editor_window(const resource_registry& resourceRegistry, uuid resourceId);

        ~material_editor_window();

        bool init(const window_update_context& ctx);
        bool update(const window_update_context& ctx);

        expected<> save_asset(asset_registry& assetRegistry) const;
        expected<> save_override_patch(asset_registry& assetRegistry) const;

    private:
        asset_registry* m_assetRegistry{};
        const resource_registry* m_resourceRegistry{};
        incremental_id_pool* m_idPool{};
        u32 m_id{};
        uuid m_assetId{};
        uuid m_owningAssetId{};
        resource_ref<material> m_resourceRef{};
        any_asset m_asset;
        resource_ptr<material> m_resource;
        material m_baseMaterial;
        material m_overrideMaterial;
        unordered_set<string> m_overriddenKeys;
        dynamic_array<material_property_descriptor> m_allPbrDescs;
        std::unordered_map<hashed_string_view, material_property_descriptor, hash<hashed_string_view>> m_propertyEditor;
        unique_ptr<artifact_picker> m_artifactPicker;
        undo_stack m_undoStack;
        bool m_hasPendingEdit{};
        hashed_string_view m_pendingName{};
        material_property_type m_pendingType{};
        variant<f32, vec2, vec3, resource_ref<texture>> m_pendingBefore{};
        variant<f32, vec2, vec3, resource_ref<texture>> m_pendingAfter{};
        bool m_isResourceOnly{};
        bool m_isOverrideMode{};
        char m_filterBuf[128]{};
        u32 m_filterLen{};

        void flush_pending_edit(material* mat);
        void reload_override_state();
        void mark_override_key(hashed_string_view name);
        void revert_override_key(hashed_string_view name);
        bool is_key_overridden(hashed_string_view name) const;
    };

    material_editor_window::material_editor_window(asset_registry& assetRegistry, uuid assetId) :
        m_assetRegistry{&assetRegistry}, m_assetId{assetId}, m_isResourceOnly{false}
    {
    }

    material_editor_window::material_editor_window(const resource_registry& resourceRegistry, uuid resourceId) :
        m_resourceRegistry{&resourceRegistry}, m_resourceRef{resourceId}, m_isResourceOnly{true}
    {
    }

    material_editor_window::~material_editor_window()
    {
        if (m_idPool)
        {
            m_idPool->release<material_editor_window>(m_id);
        }
    }

    bool material_editor_window::init(const window_update_context& ctx)
    {
        m_idPool = ctx.services.find<incremental_id_pool>();

        if (!m_idPool)
        {
            return false;
        }

        m_id = m_idPool->acquire<material_editor_window>();

        if (!m_isResourceOnly)
        {
            auto asset = m_assetRegistry->load_asset(m_assetId);

            if (!asset)
            {
                return false;
            }

            m_asset = std::move(*asset);

            if (!m_asset.is<material>())
            {
                return false;
            }
        }
        else
        {
            m_resource = m_resourceRegistry->get_resource(m_resourceRef);

            if (!m_resource)
            {
                return false;
            }

            m_resource.load_start_async();
        }

        pbr::properties pbr;

        auto addPropertyDesc = [this](const material_property_descriptor& desc)
        {
            m_propertyEditor.emplace(desc.name, desc);
            m_allPbrDescs.push_back(desc);
        };

        struct_apply([&](auto&&... descs) { (addPropertyDesc(descs), ...); }, pbr);

        auto* const assetEditors = ctx.services.find<asset_editor_manager>();
        auto* const assetRegistry = m_assetRegistry ? m_assetRegistry : ctx.services.find<asset_registry>();

        if (m_isResourceOnly && assetRegistry)
        {
            artifact_meta meta{};
            if (assetRegistry->find_artifact_by_id(m_resourceRef.id, meta))
            {
                m_assetRegistry = assetRegistry;
                m_owningAssetId = meta.assetId;
                m_isOverrideMode = true;
                reload_override_state();
            }
        }

        if (assetRegistry)
        {
            m_artifactPicker = allocate_unique<artifact_picker>(*assetRegistry, assetEditors);
        }
        else
        {
            m_artifactPicker = allocate_unique<artifact_picker>(*m_resourceRegistry, assetEditors);
        }

        return true;
    }

    void material_editor_window::reload_override_state()
    {
        if (!m_isOverrideMode || !m_assetRegistry)
        {
            return;
        }

        m_overriddenKeys.clear();

        string_builder basePath;
        if (m_assetRegistry->get_artifact_path(m_resourceRef.id, basePath))
        {
            if (m_baseMaterial.load(basePath))
            {
                if (const auto e = m_overrideMaterial.load(basePath); !e)
                {
                    log::warn("Failed to load base material '{}' for override editing: {}",
                        m_resourceRef.id,
                        e.error().message);
                }
            }
        }

        data_document patch;
        if (m_assetRegistry->find_artifact_override(m_owningAssetId, m_resourceRef.id, patch))
        {
            if (const auto e = m_overrideMaterial.apply_patch(patch); !e)
            {
                log::warn("Failed to apply material override patch for '{}': {}",
                    m_resourceRef.id,
                    e.error().message);
            }

            const u32 props = patch.find_child(patch.get_root(), "properties"_hsv);
            if (props != data_node::Invalid && patch.is_object(props))
            {
                for (const u32 child : patch.children(props))
                {
                    m_overriddenKeys.emplace(patch.get_node_name(child).as<string>());
                }
            }
        }
    }

    void material_editor_window::mark_override_key(hashed_string_view name)
    {
        if (m_isOverrideMode)
        {
            m_overriddenKeys.emplace(name.as<string>());
        }
    }

    void material_editor_window::revert_override_key(hashed_string_view name)
    {
        if (!m_isOverrideMode || !m_assetRegistry)
        {
            return;
        }

        m_overriddenKeys.erase(name.as<string>());

        if (const auto e = save_override_patch(*m_assetRegistry); !e)
        {
            log::error("Failed to save material override patch for {}: {}", m_resourceRef.id, e.error().message);
        }

        reload_override_state();
    }

    bool material_editor_window::is_key_overridden(hashed_string_view name) const
    {
        return m_isOverrideMode && m_overriddenKeys.contains(name.as<string>());
    }

    bool material_editor_window::update(const window_update_context& ctx)
    {
        bool isOpen{true};
        auto* const shell = ctx.services.find<ui_shell>();
        if (!shell)
        {
            return isOpen;
        }

        string_builder builder;
        builder.format("material_editor_{}", m_id);
        const hashed_string_view panelId = builder.as<hashed_string_view>();

        if (shell->begin_panel(panelId, "Material Editor", &isOpen, ui::dock_zone::none))
        {
            const material* readOnlyMaterial{};
            material* mutableMaterial{};

            if (m_isOverrideMode)
            {
                mutableMaterial = &m_overrideMaterial;
                readOnlyMaterial = &m_overrideMaterial;
            }
            else if (m_isResourceOnly)
            {
                readOnlyMaterial = m_resource.get();

                if (!readOnlyMaterial && !m_resource.is_nor_loaded_or_loading())
                {
                    m_resource.load_start_async();
                }
            }
            else
            {
                mutableMaterial = m_asset.as<material>();
                readOnlyMaterial = mutableMaterial;
            }

            {
                ui::context& uiCtx = shell->ui();

                if (mutableMaterial && shell->current_panel_rect().contains(uiCtx.mouse_position()) &&
                    !uiCtx.want_capture_keyboard())
                {
                    const bool ctrlDown =
                        uiCtx.key_down(keyboard_key::left_ctrl) || uiCtx.key_down(keyboard_key::right_ctrl);
                    const bool shiftDown =
                        uiCtx.key_down(keyboard_key::left_shift) || uiCtx.key_down(keyboard_key::right_shift);
                    if (ctrlDown && uiCtx.key_pressed_this_frame(keyboard_key::z))
                    {
                        flush_pending_edit(mutableMaterial);
                        const bool changed = shiftDown ? m_undoStack.redo() : m_undoStack.undo();
                        if (changed && !save_asset(*m_assetRegistry))
                        {
                            log::error("Failed to save material {}", m_assetId);
                        }
                    }
                    else if (ctrlDown && uiCtx.key_pressed_this_frame(keyboard_key::y))
                    {
                        flush_pending_edit(mutableMaterial);
                        if (m_undoStack.redo() && !save_asset(*m_assetRegistry))
                        {
                            log::error("Failed to save material {}", m_assetId);
                        }
                    }
                }

                auto recordMatEdit = [&](hashed_string_view propName,
                                         material_property_type propType,
                                         variant<f32, vec2, vec3, resource_ref<texture>> before,
                                         variant<f32, vec2, vec3, resource_ref<texture>> after)
                {
                    if (m_hasPendingEdit && m_pendingName == propName)
                    {
                        m_pendingAfter = after;
                        return;
                    }
                    flush_pending_edit(mutableMaterial);
                    m_hasPendingEdit = true;
                    m_pendingName = propName;
                    m_pendingType = propType;
                    m_pendingBefore = before;
                    m_pendingAfter = after;
                    if (!uiCtx.mouse_down_this_frame(mouse_key::left))
                    {
                        flush_pending_edit(mutableMaterial);
                    }
                };

                {
                    ui::filter_input(uiCtx,
                        uiCtx.make_id("material_filter"),
                        m_filterBuf,
                        m_filterLen,
                        u32(array_size(m_filterBuf) - 1),
                        "Filter properties..."_hsv,
                        {.width = ui::percent_size(1.f)});

                    const string_view filterView{m_filterBuf, m_filterLen};

                    auto matches_filter = [&](string_view name) -> bool
                    {
                        if (filterView.empty())
                        {
                            return true;
                        }
                        if (filterView.size() > name.size())
                        {
                            return false;
                        }
                        auto lower = [](char c) -> char
                        { return (c >= 'A' && c <= 'Z') ? char(c + ('a' - 'A')) : c; };
                        const usize limit = name.size() - filterView.size();
                        for (usize i = 0; i <= limit; ++i)
                        {
                            bool ok = true;
                            for (usize j = 0; j < filterView.size(); ++j)
                            {
                                if (lower(name[i + j]) != lower(filterView[j]))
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

                    auto root = ui::scroll_area(uiCtx,
                        uiCtx.make_id("mat_scroll"),
                        {
                            .backgroundColor = uiCtx.get_theme().panelBg,
                            .borderWidth = 0.f,
                            .cornerRadius = 0.f,
                            .padding = {6.f, 14.f, 6.f, 6.f},
                            .gap = 4.f,
                            .width = ui::percent_size(1.f),
                            .height = ui::percent_size(1.f),
                        });

                    property_table::set_ui_context(&uiCtx);

                    if (m_isOverrideMode && !m_overriddenKeys.empty() && m_assetRegistry)
                    {
                        if (ui::button(uiCtx, uiCtx.make_id("reset_all_overrides"), "Reset All Overrides"_hsv))
                        {
                            m_overriddenKeys.clear();
                            if (const auto e = m_assetRegistry->clear_artifact_override(m_owningAssetId, m_resourceRef.id); !e)
                            {
                                log::error("Failed to clear material overrides for {}: {}",
                                    m_resourceRef.id,
                                    e.error().message);
                            }
                            reload_override_state();
                        }
                    }

                    const bool tableBegun =
                        m_isOverrideMode ? property_table::begin_with_action_column() : property_table::begin();

                    if (readOnlyMaterial && tableBegun)
                    {
                        if (!mutableMaterial)
                        {
                            uiCtx.begin_disabled();
                        }

                        bool modified = false;
                        string keyToRevert;

                        m_artifactPicker->set_window_manager(&ctx.windowManager);

                        u32 propIdx = 0;
                        auto edit_single_property = [&](const material_property& property, bool isPresent)
                        {
                            ++propIdx;
                            if (!matches_filter(property.name))
                            {
                                return;
                            }
                            const bool isOverridden = is_key_overridden(property.name);
                            builder.clear();
                            if (isOverridden)
                            {
                                builder.format("* {}", property.name);
                            }
                            else
                            {
                                builder.format("{}", property.name);
                            }
                            const cstring_view propertyName{builder};
                            const int id = int(propIdx);

                            const auto propertyIt = m_propertyEditor.find(property.name);

                            [[maybe_unused]] bool isCorrectType = false;

                            if (propertyIt != m_propertyEditor.end())
                            {
                                switch (propertyIt->second.type)
                                {
                                case material_property_type::f32: {

                                    auto r = property.as<f32>();

                                    if (r)
                                    {
                                        const f32 before = *r;
                                        if (property_table::add(id, propertyName, *r) && mutableMaterial)
                                        {
                                            modified = true;
                                            mutableMaterial->set_property<material_type_tag::none>(property.name, *r);
                                            mark_override_key(property.name);
                                            recordMatEdit(property.name, propertyIt->second.type, before, *r);
                                        }

                                        isCorrectType = true;
                                    }
                                }
                                break;

                                case material_property_type::linear_color_rgb_f32: {
                                    auto r = property.as<vec3>();

                                    if (r)
                                    {
                                        const vec3 before = *r;
                                        if (property_table::add_color(id, propertyName, *r) && mutableMaterial)
                                        {
                                            modified = true;
                                            mutableMaterial->set_property<material_type_tag::linear_color>(
                                                property.name,
                                                *r);
                                            mark_override_key(property.name);
                                            recordMatEdit(property.name, propertyIt->second.type, before, *r);
                                        }

                                        isCorrectType = true;
                                    }
                                }
                                break;

                                case material_property_type::vec2: {
                                    auto r = property.as<vec2>();

                                    if (r)
                                    {
                                        const vec2 before = *r;
                                        if (property_table::add(id, propertyName, *r) && mutableMaterial)
                                        {
                                            modified = true;
                                            mutableMaterial->set_property<material_type_tag::none>(property.name, *r);
                                            mark_override_key(property.name);
                                            recordMatEdit(property.name, propertyIt->second.type, before, *r);
                                        }

                                        isCorrectType = true;
                                    }
                                }
                                break;

                                case material_property_type::vec3: {
                                    auto r = property.as<vec3>();

                                    if (r)
                                    {
                                        const vec3 before = *r;
                                        if (property_table::add(id, propertyName, *r) && mutableMaterial)
                                        {
                                            modified = true;
                                            mutableMaterial->set_property<material_type_tag::none>(property.name, *r);
                                            mark_override_key(property.name);
                                            recordMatEdit(property.name, propertyIt->second.type, before, *r);
                                        }

                                        isCorrectType = true;
                                    }
                                }
                                break;

                                case material_property_type::texture: {
                                    auto r = property.as<resource_ref<texture>>();

                                    if (r)
                                    {
                                        const resource_ref<texture> before = *r;
                                        if (property_table::add(id,
                                                propertyName,
                                                r->id,
                                                *m_artifactPicker,
                                                resource_type<texture>) &&
                                            mutableMaterial)
                                        {
                                            modified = true;
                                            mutableMaterial->set_property<material_type_tag::none>(property.name, *r);
                                            mark_override_key(property.name);
                                            recordMatEdit(property.name, propertyIt->second.type, before, *r);
                                        }

                                        isCorrectType = true;
                                    }
                                }
                                break;

                                default:
                                    break;
                                }

                                OBLO_ASSERT(isCorrectType || !isPresent);

                                if (m_isOverrideMode &&
                                    property_table::add_action_button(id, ICON_FA_ROTATE_LEFT, isOverridden))
                                {
                                    keyToRevert = property.name.as<string>();
                                }
                            }
                        };

                        for (const auto& property : readOnlyMaterial->get_properties())
                        {
                            edit_single_property(property, true);
                        }

                        if (m_isOverrideMode)
                        {
                            for (const auto& desc : m_allPbrDescs)
                            {
                                if (readOnlyMaterial->get_property(desc.name) != nullptr)
                                {
                                    continue;
                                }

                                const material_property defaultProp{
                                    .name = desc.name,
                                    .type = desc.type,
                                    .storage = desc.defaultValue,
                                };
                                edit_single_property(defaultProp, false);
                            }
                        }

                        property_table::end();

                        if (!keyToRevert.empty())
                        {
                            revert_override_key(hashed_string_view{keyToRevert});
                        }

                        if (!mutableMaterial)
                        {
                            uiCtx.end_disabled();
                        }

                        if (m_hasPendingEdit && !uiCtx.mouse_down_this_frame(mouse_key::left))
                        {
                            flush_pending_edit(mutableMaterial);
                        }

                        if (modified)
                        {
                            if (!save_asset(*m_assetRegistry))
                            {
                                log::error("Failed to save material {}", m_assetId);
                            }
                        }
                    }

                    property_table::set_ui_context(nullptr);
                }
            }

            shell->end_panel();
        }

        if (!isOpen)
        {
            shell->remove_panel(panelId);
        }

        return isOpen;
    }

    void material_editor_window::flush_pending_edit(material* mat)
    {
        if (!m_hasPendingEdit || !mat)
        {
            m_hasPendingEdit = false;
            return;
        }

        class material_property_command final : public undo_command
        {
        public:
            using value_type = variant<f32, vec2, vec3, resource_ref<texture>>;

            material_property_command(material& mat,
                hashed_string_view name,
                material_property_type type,
                const value_type& before,
                const value_type& after) :
                m_material{mat}, m_name{name}, m_type{type}, m_before{before}, m_after{after}
            {
                string_builder sb;
                sb.format("Edit Material {}", name);
                m_description = sb.view();
            }

            void execute() override
            {
                apply(m_after);
            }

            void undo() override
            {
                apply(m_before);
            }

            string_view description() const override
            {
                return m_description;
            }

        private:
            void apply(const value_type& v)
            {
                switch (m_type)
                {
                case material_property_type::f32:
                    if (v.is<f32>())
                    {
                        m_material.set_property<material_type_tag::none>(m_name, v.as<f32>());
                    }
                    break;
                case material_property_type::linear_color_rgb_f32:
                    if (v.is<vec3>())
                    {
                        m_material.set_property<material_type_tag::linear_color>(m_name, v.as<vec3>());
                    }
                    break;
                case material_property_type::vec2:
                    if (v.is<vec2>())
                    {
                        m_material.set_property<material_type_tag::none>(m_name, v.as<vec2>());
                    }
                    break;
                case material_property_type::vec3:
                    if (v.is<vec3>())
                    {
                        m_material.set_property<material_type_tag::none>(m_name, v.as<vec3>());
                    }
                    break;
                case material_property_type::texture:
                    if (v.is<resource_ref<texture>>())
                    {
                        m_material.set_property<material_type_tag::none>(m_name, v.as<resource_ref<texture>>());
                    }
                    break;
                default:
                    break;
                }
            }

        private:
            material& m_material;
            hashed_string_view m_name;
            material_property_type m_type;
            value_type m_before;
            value_type m_after;
            string m_description;
        };

        m_undoStack.push_executed(allocate_unique<material_property_command>(*mat,
            m_pendingName,
            m_pendingType,
            m_pendingBefore,
            m_pendingAfter));

        m_hasPendingEdit = false;
        m_pendingName = {};
    }

    expected<> material_editor_window::save_asset(asset_registry& assetRegistry) const
    {
        if (m_isOverrideMode)
        {
            return save_override_patch(assetRegistry);
        }

        return assetRegistry.save_asset(m_asset, m_assetId);
    }

    expected<> material_editor_window::save_override_patch(asset_registry& assetRegistry) const
    {
        dynamic_array<hashed_string_view> keys;
        keys.reserve(m_overriddenKeys.size());
        for (const auto& k : m_overriddenKeys)
        {
            keys.emplace_back(k);
        }

        if (keys.empty())
        {
            return assetRegistry.clear_artifact_override(m_owningAssetId, m_resourceRef.id);
        }

        data_document doc;
        doc.init();
        if (const auto e = m_overrideMaterial.save_patch(doc, keys); !e)
        {
            return e;
        }

        const u32 propsNode = doc.find_child(doc.get_root(), "properties"_hsv);
        if (propsNode == data_node::Invalid || doc.children_count(propsNode) == 0)
        {
            return assetRegistry.clear_artifact_override(m_owningAssetId, m_resourceRef.id);
        }

        return assetRegistry.set_artifact_override(m_owningAssetId, m_resourceRef.id, doc);
    }

    // Material editor

    expected<> material_editor::open(
        window_manager& wm, asset_registry& assetRegistry, window_handle parent, uuid assetId)
    {
        const auto h = wm.create_child_window<material_editor_window>(parent, {}, {}, assetRegistry, assetId);

        if (!h)
        {
            return "Editor operation failed"_err;
        }

        m_editor = h;

        return no_error;
    }

    void material_editor::close(window_manager& wm)
    {
        wm.destroy_window(m_editor);
        m_editor = {};
    }

    expected<> material_editor::save(window_manager& wm, asset_registry& assetRegistry)
    {
        auto* const materialEditor = wm.try_access<material_editor_window>(m_editor);

        if (!materialEditor)
        {
            return "Editor operation failed"_err;
        }

        return materialEditor->save_asset(assetRegistry);
    }

    window_handle material_editor::get_window() const
    {
        return m_editor;
    }

    // Material viewer

    expected<> material_viewer::open(
        window_manager& wm, const resource_registry& resourceRegistry, window_handle parent, uuid resourceId)
    {
        const auto h = wm.create_child_window<material_editor_window>(parent, {}, {}, resourceRegistry, resourceId);

        if (!h)
        {
            return "Editor operation failed"_err;
        }

        m_editor = h;

        return no_error;
    }

    void material_viewer::close(window_manager& wm)
    {
        wm.destroy_window(m_editor);
        m_editor = {};
    }

    window_handle material_viewer::get_window() const
    {
        return m_editor;
    }
}