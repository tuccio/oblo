#include <oblo/editor/ui/property_table.hpp>

#include <oblo/core/array_size.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/core/uuid.hpp>
#include <oblo/editor/ui/artifact_picker.hpp>
#include <oblo/editor/ui/constants.hpp>
#include <oblo/math/angle.hpp>
#include <oblo/math/mat4.hpp>
#include <oblo/math/quaternion.hpp>
#include <oblo/math/vec2.hpp>
#include <oblo/math/vec3.hpp>
#include <oblo/math/vec3u.hpp>
#include <oblo/math/vec4.hpp>
#include <oblo/reflection/reflection_registry.hpp>
#include <oblo/ui/ui.hpp>

#include <cstring>
#include <limits>

namespace oblo::editor
{
    namespace
    {
        ui::context* g_uiCtx = nullptr;

        void ui_setup_property(string_view name)
        {
            ui::table_next_row(*g_uiCtx);
            ui::table_set_column_index(*g_uiCtx, 0);
            ui::label(*g_uiCtx, {}, hashed_string_view{name}, {.width = ui::percent_size(1.f), .ellipsis = true});
            ui::table_set_column_index(*g_uiCtx, 1);
        }
    }

    void property_table::set_ui_context(ui::context* ctx)
    {
        g_uiCtx = ctx;
    }

    ui::context* property_table::get_ui_context()
    {
        return g_uiCtx;
    }

    bool property_table::begin()
    {
        return begin({}, 0.f);
    }

    bool property_table::begin(const vec2&, f32)
    {
        if (!g_uiCtx)
        {
            return false;
        }

        if (ui::begin_table(*g_uiCtx, g_uiCtx->make_id("prop_table"), 2))
        {
            ui::table_setup_column(*g_uiCtx, 0, "Name"_hsv, 0.42f);
            ui::table_setup_column(*g_uiCtx, 1, "Value"_hsv, 0.58f);
            return true;
        }
        return false;
    }

    bool property_table::begin_with_action_column()
    {
        if (!g_uiCtx)
        {
            return false;
        }

        if (ui::begin_table(*g_uiCtx, g_uiCtx->make_id("prop_table"), 3))
        {
            ui::table_setup_column(*g_uiCtx, 0, "Name"_hsv, 0.40f);
            ui::table_setup_column(*g_uiCtx, 1, "Value"_hsv, 0.52f);
            ui::table_setup_column(*g_uiCtx, 2, "Action"_hsv, 0.08f);
            return true;
        }
        return false;
    }

    bool property_table::add_action_button(id_t id, string_view icon, bool enabled)
    {
        if (!g_uiCtx)
        {
            return false;
        }

        ui::context& u = *g_uiCtx;
        const auto& t = u.get_theme();
        ui::table_set_column_index(u, 2);

        const ui::layout_id btnId = u.make_id(u32(id) ^ 0x9e3779b9u);
        const bool hov = enabled && u.is_hovered(btnId);

        auto btn = ui::container_builder{}
                       .id(btnId)
                       .width(ui::fixed_size(24.f))
                       .height(ui::fixed_size(22.f))
                       .background_color(hov ? t.frameBgHovered : ui::color{0.f, 0.f, 0.f, 0.f})
                       .corner_radius(3.f)
                       .align(ui::alignment::center())
                       .build(u.get_layout());

        ui::label(u,
            {},
            hashed_string_view{icon},
            {
                .textColor = enabled ? t.text : t.textDisabled,
                .padding = {},
            });

        return enabled && u.was_clicked(btnId);
    }

    void property_table::end()
    {
        if (g_uiCtx)
        {
            ui::end_table(*g_uiCtx);
        }
    }

    void property_table::add_empty(string_view name)
    {
        if (g_uiCtx)
        {
            ui_setup_property(name);
        }
    }

    bool property_table::add(id_t id, string_view name, bool& v)
    {
        if (!g_uiCtx)
        {
            return false;
        }

        ui_setup_property(name);
        return ui::checkbox(*g_uiCtx, g_uiCtx->make_id(u32(id)), v, ""_hsv);
    }

    bool property_table::add(id_t id, string_view name, i32& v)
    {
        if (!g_uiCtx)
        {
            return false;
        }

        ui_setup_property(name);
        i64 val = v;
        if (ui::drag_int(*g_uiCtx, g_uiCtx->make_id(u32(id)), val, 0.5f, 0, 0, ui::percent_size(1.f)))
        {
            v = i32(val);
            return true;
        }
        return false;
    }

    bool property_table::add(id_t id, string_view name, i64& v)
    {
        if (!g_uiCtx)
        {
            return false;
        }

        ui_setup_property(name);
        return ui::drag_int(*g_uiCtx, g_uiCtx->make_id(u32(id)), v, 0.5f, 0, 0, ui::percent_size(1.f));
    }

    bool property_table::add(id_t id, string_view name, u32& v)
    {
        if (!g_uiCtx)
        {
            return false;
        }

        ui_setup_property(name);
        i64 val = i64(v);
        if (ui::drag_int(*g_uiCtx,
                g_uiCtx->make_id(u32(id)),
                val,
                0.5f,
                0,
                i64(std::numeric_limits<u32>::max()),
                ui::percent_size(1.f)))
        {
            v = u32(max(i64(0), val));
            return true;
        }
        return false;
    }

    bool property_table::add(id_t id, string_view name, u64& v)
    {
        if (!g_uiCtx)
        {
            return false;
        }

        ui_setup_property(name);
        i64 val = i64(min(v, u64(std::numeric_limits<i64>::max())));
        if (ui::drag_int(*g_uiCtx,
                g_uiCtx->make_id(u32(id)),
                val,
                0.5f,
                0,
                std::numeric_limits<i64>::max(),
                ui::percent_size(1.f)))
        {
            v = u64(max(i64(0), val));
            return true;
        }
        return false;
    }

    bool property_table::add(id_t id, string_view name, f32& v)
    {
        if (!g_uiCtx)
        {
            return false;
        }

        ui_setup_property(name);
        return ui::drag_float(*g_uiCtx, g_uiCtx->make_id(u32(id)), v, 0.05f, 0.f, 0.f, ui::percent_size(1.f));
    }

    bool property_table::add(id_t id, string_view name, vec2& v)
    {
        if (!g_uiCtx)
        {
            return false;
        }

        ui_setup_property(name);
        bool modified = false;
        g_uiCtx->push_id(u32(id));
        auto row = ui::container_builder{}
                       .direction(ui::layout_direction::left_to_right)
                       .width(ui::percent_size(1.f))
                       .height(ui::fit_size())
                       .gap(4.f)
                       .build(g_uiCtx->get_layout());
        modified |=
            ui::drag_float(*g_uiCtx, g_uiCtx->make_id("x"), v.x, 0.05f, 0.f, 0.f, ui::percent_size(0.5f), colors::red);
        modified |= ui::drag_float(*g_uiCtx,
            g_uiCtx->make_id("y"),
            v.y,
            0.05f,
            0.f,
            0.f,
            ui::percent_size(0.5f),
            colors::green);
        g_uiCtx->pop_id();
        return modified;
    }

    bool property_table::add(id_t id, string_view name, vec3& v)
    {
        if (!g_uiCtx)
        {
            return false;
        }

        ui_setup_property(name);
        bool modified = false;
        g_uiCtx->push_id(u32(id));
        auto row = ui::container_builder{}
                       .direction(ui::layout_direction::left_to_right)
                       .width(ui::percent_size(1.f))
                       .height(ui::fit_size())
                       .gap(4.f)
                       .build(g_uiCtx->get_layout());
        modified |= ui::drag_float(*g_uiCtx,
            g_uiCtx->make_id("x"),
            v.x,
            0.05f,
            0.f,
            0.f,
            ui::percent_size(0.333f),
            colors::red);

        modified |= ui::drag_float(*g_uiCtx,
            g_uiCtx->make_id("y"),
            v.y,
            0.05f,
            0.f,
            0.f,
            ui::percent_size(0.333f),
            colors::green);

        modified |= ui::drag_float(*g_uiCtx,
            g_uiCtx->make_id("z"),
            v.z,
            0.05f,
            0.f,
            0.f,
            ui::percent_size(0.334f),
            colors::blue);
        g_uiCtx->pop_id();

        return modified;
    }

    bool property_table::add(id_t id, string_view name, vec3u& v)
    {
        if (!g_uiCtx)
        {
            return false;
        }

        ui_setup_property(name);
        bool modified = false;
        g_uiCtx->push_id(u32(id));
        auto row = ui::container_builder{}
                       .direction(ui::layout_direction::left_to_right)
                       .width(ui::percent_size(1.f))
                       .height(ui::fit_size())
                       .gap(4.f)
                       .build(g_uiCtx->get_layout());

        constexpr i64 maxU32 = i64(std::numeric_limits<u32>::max());
        auto dragAxis = [&](const char* axis, u32& component, f32 widthPct, ui::color accent)
        {
            i64 val = i64(component);
            if (ui::drag_int(*g_uiCtx,
                    g_uiCtx->make_id(axis),
                    val,
                    0.5f,
                    0,
                    maxU32,
                    ui::percent_size(widthPct),
                    accent))
            {
                component = u32(max(i64(0), val));
                modified = true;
            }
        };

        dragAxis("x", v.x, 0.333f, colors::red);
        dragAxis("y", v.y, 0.333f, colors::green);
        dragAxis("z", v.z, 0.334f, colors::blue);
        g_uiCtx->pop_id();

        return modified;
    }

    bool property_table::add(id_t id, string_view name, vec4& v)
    {
        if (!g_uiCtx)
        {
            return false;
        }

        ui_setup_property(name);
        bool modified = false;
        g_uiCtx->push_id(u32(id));
        auto row = ui::container_builder{}
                       .direction(ui::layout_direction::left_to_right)
                       .width(ui::percent_size(1.f))
                       .height(ui::fit_size())
                       .gap(4.f)
                       .build(g_uiCtx->get_layout());
        modified |=
            ui::drag_float(*g_uiCtx, g_uiCtx->make_id("x"), v.x, 0.05f, 0.f, 0.f, ui::percent_size(0.25f), colors::red);

        modified |= ui::drag_float(*g_uiCtx,
            g_uiCtx->make_id("y"),
            v.y,
            0.05f,
            0.f,
            0.f,
            ui::percent_size(0.25f),
            colors::green);

        modified |= ui::drag_float(*g_uiCtx,
            g_uiCtx->make_id("z"),
            v.z,
            0.05f,
            0.f,
            0.f,
            ui::percent_size(0.25f),
            colors::blue);

        modified |= ui::drag_float(*g_uiCtx,
            g_uiCtx->make_id("w"),
            v.w,
            0.05f,
            0.f,
            0.f,
            ui::percent_size(0.25f),
            colors::yellow);

        g_uiCtx->pop_id();
        return modified;
    }

    bool property_table::add(id_t id, string_view name, mat4& v)
    {
        if (!g_uiCtx)
        {
            return false;
        }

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

            modified |= ui::drag_float(*g_uiCtx,
                g_uiCtx->make_id("x"),
                t.columns[i].x,
                0.05f,
                0.f,
                0.f,
                ui::percent_size(0.25f),
                colors::red);

            modified |= ui::drag_float(*g_uiCtx,
                g_uiCtx->make_id("y"),
                t.columns[i].y,
                0.05f,
                0.f,
                0.f,
                ui::percent_size(0.25f),
                colors::green);

            modified |= ui::drag_float(*g_uiCtx,
                g_uiCtx->make_id("z"),
                t.columns[i].z,
                0.05f,
                0.f,
                0.f,
                ui::percent_size(0.25f),
                colors::blue);

            modified |= ui::drag_float(*g_uiCtx,
                g_uiCtx->make_id("w"),
                t.columns[i].w,
                0.05f,
                0.f,
                0.f,
                ui::percent_size(0.25f),
                colors::yellow);

            g_uiCtx->pop_id();
        }

        g_uiCtx->pop_id();

        if (modified)
        {
            v = transpose(t);
        }

        return modified;
    }

    bool property_table::add(id_t id, string_view name, quaternion& v)
    {
        if (!g_uiCtx)
        {
            return false;
        }

        ui_setup_property(name);
        auto [z, y, x] = quaternion::to_euler_zyx_intrinsic(degrees_tag{}, v);
        bool modified = false;
        g_uiCtx->push_id(u32(id));
        auto row = ui::container_builder{}
                       .direction(ui::layout_direction::left_to_right)
                       .width(ui::percent_size(1.f))
                       .height(ui::fit_size())
                       .gap(4.f)
                       .build(g_uiCtx->get_layout());
        modified |=
            ui::drag_float(*g_uiCtx, g_uiCtx->make_id("rx"), x, 0.5f, 0.f, 0.f, ui::percent_size(0.333f), colors::red);

        modified |= ui::drag_float(*g_uiCtx,
            g_uiCtx->make_id("ry"),
            y,
            0.5f,
            0.f,
            0.f,
            ui::percent_size(0.333f),
            colors::green);

        modified |=
            ui::drag_float(*g_uiCtx, g_uiCtx->make_id("rz"), z, 0.5f, 0.f, 0.f, ui::percent_size(0.334f), colors::blue);

        g_uiCtx->pop_id();

        if (modified)
        {
            v = quaternion::from_euler_zyx_intrinsic(degrees_tag{}, {z, y, x});
        }
        return modified;
    }

    bool property_table::add(id_t id, string_view name, degrees& v)
    {
        if (!g_uiCtx)
        {
            return false;
        }

        ui_setup_property(name);
        return ui::drag_float(*g_uiCtx, g_uiCtx->make_id(u32(id)), v.value, 0.5f, 0.f, 0.f, ui::percent_size(1.f));
    }

    bool property_table::add(id_t id, string_view name, radians& v)
    {
        if (!g_uiCtx)
        {
            return false;
        }

        ui_setup_property(name);
        degrees d{v};
        if (ui::drag_float(*g_uiCtx, g_uiCtx->make_id(u32(id)), d.value, 0.5f, 0.f, 0.f, ui::percent_size(1.f)))
        {
            v = radians{d};
            return true;
        }
        return false;
    }

    bool property_table::add_color(id_t id, string_view name, vec3& v)
    {
        if (!g_uiCtx)
        {
            return false;
        }

        ui_setup_property(name);
        f32 rgb[3]{v.x, v.y, v.z};
        if (ui::color_edit3(*g_uiCtx, g_uiCtx->make_id(u32(id)), rgb))
        {
            v = {rgb[0], rgb[1], rgb[2]};
            return true;
        }
        return false;
    }

    bool property_table::add(id_t id, string_view name, uuid& anyUuid)
    {
        if (!g_uiCtx)
        {
            return false;
        }

        ui_setup_property(name);
        char buf[37]{};
        const string_view formatted = anyUuid.format_to(buf);
        ui::label(*g_uiCtx, g_uiCtx->make_id(u32(id)), hashed_string_view{formatted});
        return false;
    }

    bool property_table::add(id_t id, string_view name, uuid& artifactId, artifact_picker& picker, const uuid& typeUuid)
    {
        if (!g_uiCtx)
        {
            return false;
        }

        ui_setup_property(name);
        if (picker.draw(*g_uiCtx, id, typeUuid, artifactId))
        {
            artifactId = picker.get_current_ref();
            return true;
        }
        return false;
    }

    bool property_table::add_human_readable_bytes(id_t id, string_view name, usize bytes)
    {
        if (!g_uiCtx)
        {
            return false;
        }

        ui_setup_property(name);
        string_builder formatted;
        if (bytes >= (1ull << 30))
        {
            formatted.format("{:.2f} GiB", f64(bytes) / f64(1ull << 30));
        }
        else if (bytes >= (1ull << 20))
        {
            formatted.format("{:.2f} MiB", f64(bytes) / f64(1ull << 20));
        }
        else if (bytes >= (1ull << 10))
        {
            formatted.format("{:.2f} KiB", f64(bytes) / f64(1ull << 10));
        }
        else
        {
            formatted.format("{} B", bytes);
        }
        ui::label(*g_uiCtx, g_uiCtx->make_id(u32(id)), formatted.as<hashed_string_view>());
        return false;
    }

    bool property_table::add_enum(
        id_t id, string_view name, void* v, const type_id& typeId, const reflection::reflection_registry& reflection)
    {
        if (!g_uiCtx)
        {
            return false;
        }

        ui_setup_property(name);
        const auto e = reflection.find_enum(typeId);
        if (!e)
        {
            return false;
        }
        const auto names = reflection.get_enumerator_names(e);
        const auto values = reflection.get_enumerator_values(e);
        const auto typeHandle = reflection.find_type(typeId);
        const auto& typeData = reflection.get_type_data(typeHandle);
        usize currentIdx = 0;
        for (usize i = 0; i < names.size(); ++i)
        {
            if (std::memcmp(v, values.data() + i * typeData.size, typeData.size) == 0)
            {
                currentIdx = i;
                break;
            }
        }
        const hashed_string_view header =
            currentIdx < names.size() ? hashed_string_view{string_view{names[currentIdx]}} : "?"_hsv;
        bool modified = false;
        ui::combo_box_builder combo{*g_uiCtx, g_uiCtx->make_id(u32(id)), header};
        const ui::id_scope enumScope{*g_uiCtx, u32(id)};
        for (usize i = 0; i < names.size(); ++i)
        {
            if (combo.add_item(g_uiCtx->make_id(u32(i)), hashed_string_view{string_view{names[i]}}))
            {
                std::memcpy(v, values.data() + i * typeData.size, typeData.size);
                modified = true;
            }
        }
        return modified;
    }

    ui::text_input_result property_table::add_input_text(
        id_t id, string_view name, char* buffer, u32& length, u32 capacity)
    {
        if (!g_uiCtx || !buffer || capacity == 0)
        {
            return {};
        }

        ui_setup_property(name);
        return ui::text_input(*g_uiCtx,
            g_uiCtx->make_id(u32(id)),
            buffer,
            length,
            capacity,
            {},
            {.width = ui::percent_size(1.f)});
    }
}
