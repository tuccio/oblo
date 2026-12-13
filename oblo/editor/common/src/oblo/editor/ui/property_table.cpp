#include <oblo/editor/ui/property_table.hpp>

#include <oblo/core/array_size.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/editor/ui/artifact_picker.hpp>
#include <oblo/editor/ui/constants.hpp>
#include <oblo/editor/ui/widgets.hpp>
#include <oblo/math/angle.hpp>
#include <oblo/math/mat4.hpp>
#include <oblo/math/quaternion.hpp>
#include <oblo/math/vec2.hpp>
#include <oblo/math/vec3.hpp>
#include <oblo/math/vec4.hpp>
#include <oblo/reflection/reflection_registry.hpp>
#include <oblo/ui/ui.hpp>

namespace oblo::editor
{
    namespace
    {
        f32 g_RowHeight = 0.f;
        ui::context* g_uiCtx = nullptr;

        void ui_setup_property(string_view name)
        {
            ui::table_next_row(*g_uiCtx);
            ui::table_set_column_index(*g_uiCtx, 0);
            ui::label(*g_uiCtx,
                g_uiCtx->make_id(name),
                hashed_string_view{name},
                {.width = ui::percent_size(1.f), .ellipsis = true});
            ui::table_set_column_index(*g_uiCtx, 1);
        }

        void setup_property_width()
        {
            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
        }

        void setup_property(string_view name)
        {
            ImGui::TableNextRow();

            ImGui::TableSetColumnIndex(0);

            ImGui::Dummy({0, g_RowHeight});
            ImGui::SameLine();

            const f32 verticalAlign = (g_RowHeight - ImGui::GetTextLineHeight()) * .5f;

            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + max(0.f, verticalAlign));

            ImGui::TextUnformatted(name.begin(), name.end());

            ImGui::TableSetColumnIndex(1);

            setup_property_width();
        }
    }

    void property_table::set_ui_context(ui::context* ctx)
    {
        g_uiCtx = ctx;
    }

    bool property_table::begin()
    {
        constexpr f32 defaultRowHeight = 28.f;
        return begin(vec2{}, defaultRowHeight);
    }

    bool property_table::begin(const vec2& size, f32 rowHeight)
    {
        if (g_uiCtx)
        {
            g_RowHeight = rowHeight;
            if (ui::begin_table(*g_uiCtx, g_uiCtx->make_id("property_table"), 2))
            {
                ui::table_setup_column(*g_uiCtx, 0, "Property"_hsv, 1.f);
                ui::table_setup_column(*g_uiCtx, 1, "Value"_hsv, 1.5f);
                return true;
            }
            return false;
        }

        if (ImGui::BeginTable("#property_table", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders, {size.x, size.y}))
        {
            g_RowHeight = rowHeight;

            ImGui::TableSetupColumn("Property", ImGuiTableColumnFlags_WidthFixed);
            ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);
            return true;
        }

        return false;
    }

    void property_table::end()
    {
        if (g_uiCtx)
        {
            ui::end_table(*g_uiCtx);
            return;
        }

        ImGui::EndTable();
    }

    void property_table::add_empty(string_view name)
    {
        if (g_uiCtx)
        {
            ui_setup_property(name);
            return;
        }

        setup_property(name);
    }

    bool property_table::add(id_t id, string_view name, bool& v)
    {
        if (g_uiCtx)
        {
            ui_setup_property(name);
            return ui::checkbox(*g_uiCtx, g_uiCtx->make_id(u32(id)), v, ""_hsv);
        }

        setup_property(name);

        ImGui::PushID(id);
        const bool r = ImGui::Checkbox("", &v);
        ImGui::PopID();
        return r;
    }

    bool property_table::add(id_t id, string_view name, i32& v)
    {
        if (g_uiCtx)
        {
            ui_setup_property(name);
            i64 iv = v;
            if (ui::drag_int(
                    *g_uiCtx, g_uiCtx->make_id(u32(id)), iv, 1.f, 0, 0, ui::percent_size(1.f)))
            {
                v = i32(iv);
                return true;
            }
            return false;
        }

        setup_property(name);

        ImGui::PushID(id);
        const bool r = ImGui::DragScalar("", ImGuiDataType_S32, &v);
        ImGui::PopID();
        return r;
    }

    bool property_table::add(id_t id, string_view name, i64& v)
    {
        if (g_uiCtx)
        {
            ui_setup_property(name);
            i64 iv = v;
            if (ui::drag_int(
                    *g_uiCtx, g_uiCtx->make_id(u32(id)), iv, 1.f, 0, 0, ui::percent_size(1.f)))
            {
                v = iv;
                return true;
            }
            return false;
        }

        setup_property(name);

        ImGui::PushID(id);
        const bool r = ImGui::DragScalar("", ImGuiDataType_S64, &v);
        ImGui::PopID();
        return r;
    }

    bool property_table::add(id_t id, string_view name, u32& v)
    {
        if (g_uiCtx)
        {
            ui_setup_property(name);
            i64 iv = v;
            if (ui::drag_int(
                    *g_uiCtx, g_uiCtx->make_id(u32(id)), iv, 1.f, 0, 0, ui::percent_size(1.f)))
            {
                v = iv < 0 ? 0u : u32(iv);
                return true;
            }
            return false;
        }

        setup_property(name);

        ImGui::PushID(id);
        const bool r = ImGui::DragScalar("", ImGuiDataType_U32, &v);
        ImGui::PopID();
        return r;
    }

    bool property_table::add(id_t id, string_view name, u64& v)
    {
        if (g_uiCtx)
        {
            ui_setup_property(name);
            i64 iv = v;
            if (ui::drag_int(
                    *g_uiCtx, g_uiCtx->make_id(u32(id)), iv, 1.f, 0, 0, ui::percent_size(1.f)))
            {
                v = iv < 0 ? 0ull : u64(iv);
                return true;
            }
            return false;
        }

        setup_property(name);

        ImGui::PushID(id);
        const bool r = ImGui::DragScalar("", ImGuiDataType_U64, &v);
        ImGui::PopID();
        return r;
    }

    bool property_table::add(id_t id, string_view name, f32& v)
    {
        if (g_uiCtx)
        {
            ui_setup_property(name);
            return ui::drag_float(
                *g_uiCtx, g_uiCtx->make_id(u32(id)), v, 0.1f, 0.f, 0.f, ui::percent_size(1.f));
        }

        setup_property(name);

        ImGui::PushID(id);
        const bool r = ImGui::DragFloat("", &v, 0.1f);
        ImGui::PopID();
        return r;
    }

    bool property_table::add(id_t id, string_view name, vec2& v)
    {
        if (g_uiCtx)
        {
            ui_setup_property(name);
            g_uiCtx->push_id(u32(id));
            bool r = ui::drag_float(
                *g_uiCtx, g_uiCtx->make_id("x"), v.x, 0.1f, 0.f, 0.f, ui::percent_size(0.5f), colors::red);
            r |= ui::drag_float(
                *g_uiCtx, g_uiCtx->make_id("y"), v.y, 0.1f, 0.f, 0.f, ui::percent_size(0.5f), colors::green);
            g_uiCtx->pop_id();
            return r;
        }

        setup_property(name);

        ImGui::PushID(id);
        const bool r = dragfloat_n_xyzw("", &v.x, 2, .1f);
        ImGui::PopID();
        return r;
    }

    bool property_table::add(id_t id, string_view name, vec3& v)
    {
        if (g_uiCtx)
        {
            ui_setup_property(name);
            g_uiCtx->push_id(u32(id));
            bool r = ui::drag_float(
                *g_uiCtx, g_uiCtx->make_id("x"), v.x, 0.1f, 0.f, 0.f, ui::percent_size(1.f / 3.f), colors::red);
            r |= ui::drag_float(
                *g_uiCtx, g_uiCtx->make_id("y"), v.y, 0.1f, 0.f, 0.f, ui::percent_size(1.f / 3.f), colors::green);
            r |= ui::drag_float(
                *g_uiCtx, g_uiCtx->make_id("z"), v.z, 0.1f, 0.f, 0.f, ui::percent_size(1.f / 3.f), colors::blue);
            g_uiCtx->pop_id();
            return r;
        }

        setup_property(name);

        ImGui::PushID(id);
        const bool r = dragfloat_n_xyzw("", &v.x, 3, .1f);
        ImGui::PopID();
        return r;
    }

    bool property_table::add(id_t id, string_view name, vec4& v)
    {
        if (g_uiCtx)
        {
            ui_setup_property(name);
            g_uiCtx->push_id(u32(id));
            bool r = ui::drag_float(
                *g_uiCtx, g_uiCtx->make_id("x"), v.x, 0.1f, 0.f, 0.f, ui::percent_size(0.25f), colors::red);
            r |= ui::drag_float(
                *g_uiCtx, g_uiCtx->make_id("y"), v.y, 0.1f, 0.f, 0.f, ui::percent_size(0.25f), colors::green);
            r |= ui::drag_float(
                *g_uiCtx, g_uiCtx->make_id("z"), v.z, 0.1f, 0.f, 0.f, ui::percent_size(0.25f), colors::blue);
            r |= ui::drag_float(
                *g_uiCtx, g_uiCtx->make_id("w"), v.w, 0.1f, 0.f, 0.f, ui::percent_size(0.25f), colors::yellow);
            g_uiCtx->pop_id();
            return r;
        }

        setup_property(name);

        ImGui::PushID(id);
        const bool r = dragfloat_n_xyzw("", &v.x, 4, .1f);
        ImGui::PopID();
        return r;
    }

    bool property_table::add(id_t id, string_view name, mat4& v)
    {
        if (g_uiCtx)
        {
            ui_setup_property(name);
            auto t = transpose(v);
            bool modified = false;

            g_uiCtx->push_id(u32(id));
            auto col = ui::container_builder{}
                           .direction(ui::layout_direction::top_to_bottom)
                           .width(ui::percent_size(1.f))
                           .height(ui::fit_size())
                           .gap(2.f)
                           .build(g_uiCtx->get_layout());

            for (u32 i = 0; i < array_size(t.columns); ++i)
            {
                g_uiCtx->push_id(i);
                auto row = ui::container_builder{}
                               .direction(ui::layout_direction::left_to_right)
                               .width(ui::percent_size(1.f))
                               .height(ui::fit_size())
                               .gap(4.f)
                               .build(g_uiCtx->get_layout());

                modified |= ui::drag_float(*g_uiCtx, g_uiCtx->make_id("x"), t.columns[i].x, 0.05f, 0.f, 0.f, ui::percent_size(0.25f), {0.85f, 0.25f, 0.25f, 1.f});
                modified |= ui::drag_float(*g_uiCtx, g_uiCtx->make_id("y"), t.columns[i].y, 0.05f, 0.f, 0.f, ui::percent_size(0.25f), {0.25f, 0.78f, 0.35f, 1.f});
                modified |= ui::drag_float(*g_uiCtx, g_uiCtx->make_id("z"), t.columns[i].z, 0.05f, 0.f, 0.f, ui::percent_size(0.25f), {0.25f, 0.50f, 0.90f, 1.f});
                modified |= ui::drag_float(*g_uiCtx, g_uiCtx->make_id("w"), t.columns[i].w, 0.05f, 0.f, 0.f, ui::percent_size(0.25f), {0.85f, 0.65f, 0.20f, 1.f});
                g_uiCtx->pop_id();
            }

            g_uiCtx->pop_id();

            if (modified)
            {
                v = transpose(t);
            }

            return modified;
        }

        setup_property(name);

        auto t = transpose(v);

        ImGui::PushID(id);

        bool modified = false;

        for (u32 i = 0; i < array_size(t.columns); ++i)
        {
            ImGui::PushID(i);
            setup_property_width();
            const bool r = dragfloat_n_xyzw("", &t.columns[i].x, 4, .1f);
            modified |= r;
            ImGui::PopID();
        }

        ImGui::PopID();
        return modified;
    }

    bool property_table::add(id_t id, string_view name, quaternion& v)
    {
        if (g_uiCtx)
        {
            ui_setup_property(name);
            auto [z, y, x] = quaternion::to_euler_zyx_intrinsic(degrees_tag{}, v);
            g_uiCtx->push_id(u32(id));
            bool changed = ui::drag_float(
                *g_uiCtx, g_uiCtx->make_id("x"), x, 0.5f, 0.f, 0.f, ui::percent_size(1.f / 3.f), colors::red);
            changed |= ui::drag_float(
                *g_uiCtx, g_uiCtx->make_id("y"), y, 0.5f, 0.f, 0.f, ui::percent_size(1.f / 3.f), colors::green);
            changed |= ui::drag_float(
                *g_uiCtx, g_uiCtx->make_id("z"), z, 0.5f, 0.f, 0.f, ui::percent_size(1.f / 3.f), colors::blue);
            g_uiCtx->pop_id();
            if (changed)
            {
                v = quaternion::from_euler_zyx_intrinsic(degrees_tag{}, {z, y, x});
            }
            return changed;
        }

        setup_property(name);

        auto [z, y, x] = quaternion::to_euler_zyx_intrinsic(degrees_tag{}, v);

        float values[] = {x, y, z};

        bool anyChange{false};

        ImGui::PushID(id);
        anyChange |= dragfloat_n_xyzw("", values, 3, .1f);
        ImGui::PopID();

        if (anyChange)
        {
            v = quaternion::from_euler_zyx_intrinsic(degrees_tag{}, {values[2], values[1], values[0]});
        }

        return anyChange;
    }

    bool property_table::add(id_t id, string_view name, degrees& v)
    {
        return add(id, name, v.value);
    }

    bool property_table::add(id_t id, string_view name, radians& v)
    {
        degrees d{v};
        const bool r = add(id, name, d);

        if (r)
        {
            v = radians{d};
        }

        return r;
    }

    bool property_table::add_color(id_t id, string_view name, vec3& v)
    {
        if (g_uiCtx)
        {
            ui_setup_property(name);
            return ui::color_edit3(*g_uiCtx, g_uiCtx->make_id(u32(id)), &v.x);
        }

        setup_property(name);

        ImGui::PushID(id);
        const bool r = ImGui::ColorEdit3("", &v.x);
        ImGui::PopID();
        return r;
    }

    bool property_table::add(id_t id, string_view name, uuid& anyUuid)
    {
        if (g_uiCtx)
        {
            ui_setup_property(name);
            constexpr u32 size = 36;
            char buf[size];
            anyUuid.format_to(buf);
            ui::label(*g_uiCtx, g_uiCtx->make_id(u32(id)), hashed_string_view{string_view{buf, size}});
            return false;
        }

        setup_property(name);

        constexpr u32 size = 36;
        char buf[size];
        anyUuid.format_to(buf);

        ImGui::PushID(id);
        ImGui::TextUnformatted(buf, buf + size);
        ImGui::PopID();

        return false;
    }

    bool property_table::add(id_t id, string_view name, uuid& artifactId, artifact_picker& picker, const uuid& typeUuid)
    {
        if (g_uiCtx)
        {
            ui_setup_property(name);
            if (picker.draw(*g_uiCtx, id, typeUuid, artifactId))
            {
                artifactId = picker.get_current_ref();
                return true;
            }
            return false;
        }

        setup_property(name);

        if (picker.draw(id, typeUuid, artifactId))
        {
            artifactId = picker.get_current_ref();
            return true;
        }

        return false;
    }

    bool property_table::add_human_readable_bytes(id_t id, string_view name, usize bytes)
    {
        string_builder formatted;

        constexpr const char* const units[] = {"B", "KB", "MB", "GB", "TB"};

        int i = 0;
        double count = static_cast<double>(bytes);

        while (count >= 1024 && i < 4)
        {
            count /= 1024;
            i++;
        }

        formatted.format("{:.2f} {}", count, units[i]);

        if (g_uiCtx)
        {
            ui_setup_property(name);
            ui::label(*g_uiCtx, g_uiCtx->make_id(u32(id)), formatted.as<hashed_string_view>());
            return false;
        }

        setup_property(name);

        ImGui::PushID(id);
        ImGui::TextUnformatted(formatted.c_str());
        ImGui::PopID();

        return false;
    }

    bool property_table::add_enum(
        id_t id, string_view name, void* v, const type_id& typeId, const reflection::reflection_registry& reflection)
    {
        bool modified = false;

        if (g_uiCtx)
        {
            ui_setup_property(name);
            const auto e = reflection.find_enum(typeId);
            if (e)
            {
                const auto names = reflection.get_enumerator_names(e);
                const auto values = reflection.get_enumerator_values(e);
                const u32 size = reflection.get_type_data(e).size;

                const char* preview = "<Undefined>";
                for (usize i = 0; i < names.size(); ++i)
                {
                    if (std::memcmp(&*(values.begin() + i * size), v, size) == 0)
                    {
                        preview = names[i].c_str();
                        break;
                    }
                }

                ui::combo_box_builder combo{
                    *g_uiCtx, g_uiCtx->make_id(u32(id)), hashed_string_view{preview}, {.width = ui::percent_size(1.f)}};
                for (usize i = 0; i < names.size(); ++i)
                {
                    if (combo.add_item(g_uiCtx->make_id(u32(i + 1)), hashed_string_view{names[i].c_str()}))
                    {
                        std::memcpy(v, &*(values.begin() + i * size), size);
                        modified = true;
                    }
                }
            }
            return modified;
        }

        setup_property(name);

        const auto e = reflection.find_enum(typeId);

        if (e)
        {
            const auto names = reflection.get_enumerator_names(e);
            const auto values = reflection.get_enumerator_values(e);

            const u32 size = reflection.get_type_data(e).size;

            const char* preview = "<Undefined>";

            for (usize i = 0; i < names.size(); ++i)
            {
                const auto it = values.begin() + i * size;

                if (std::memcmp(&*it, v, size) == 0)
                {
                    preview = names[i].data();
                    break;
                }
            }

            ImGui::PushID(id);

            if (ImGui::BeginCombo("", preview))
            {
                for (usize i = 0; i < names.size(); ++i)
                {
                    bool selected{};

                    if (ImGui::Selectable(names[i].data(), &selected) && selected)
                    {
                        const auto it = values.begin() + i * size;
                        std::memcpy(v, &*it, size);
                        modified = true;
                    }
                }

                ImGui::EndCombo();
            }

            ImGui::PopID();
        }

        return modified;
    }

    bool property_table::add_input_text(id_t id, string_view name, char* buffer, usize size)
    {
        if (g_uiCtx)
        {
            ui_setup_property(name);
            ui::label(*g_uiCtx, g_uiCtx->make_id(u32(id)), hashed_string_view{buffer ? buffer : ""});
            return false;
        }

        setup_property(name);

        ImGui::PushID(id);
        const bool modified = ImGui::InputText("", buffer, size);
        ImGui::PopID();

        return modified;
    }
}