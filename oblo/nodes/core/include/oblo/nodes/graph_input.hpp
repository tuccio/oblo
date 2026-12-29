#pragma once

#include <oblo/core/string/string.hpp>
#include <oblo/core/types.hpp>
#include <oblo/core/uuid.hpp>
#include <oblo/math/vec2.hpp>
#include <oblo/math/vec3.hpp>
#include <oblo/math/vec4.hpp>
#include <oblo/nodes/node_primitive_type.hpp>

#include <cstring>

namespace oblo
{
    enum class graph_input_hint : u8
    {
        none,
        color,
    };

    struct graph_input_value
    {
        f32 data[4]{0.f, 0.f, 0.f, 0.f};

        static graph_input_value from_bool(bool v)
        {
            graph_input_value out{};
            const u32 u = v ? 1u : 0u;
            std::memcpy(&out.data[0], &u, sizeof(u32));
            return out;
        }

        static graph_input_value from_i32(i32 v)
        {
            graph_input_value out{};
            std::memcpy(&out.data[0], &v, sizeof(i32));
            return out;
        }

        static graph_input_value from_u32(u32 v)
        {
            graph_input_value out{};
            std::memcpy(&out.data[0], &v, sizeof(u32));
            return out;
        }

        static graph_input_value from_f32(f32 v)
        {
            graph_input_value out{};
            out.data[0] = v;
            return out;
        }

        static graph_input_value from_vec2(const vec2& v)
        {
            graph_input_value out{};
            out.data[0] = v.x;
            out.data[1] = v.y;
            return out;
        }

        static graph_input_value from_vec3(const vec3& v)
        {
            graph_input_value out{};
            out.data[0] = v.x;
            out.data[1] = v.y;
            out.data[2] = v.z;
            return out;
        }

        static graph_input_value from_vec4(const vec4& v)
        {
            graph_input_value out{};
            out.data[0] = v.x;
            out.data[1] = v.y;
            out.data[2] = v.z;
            out.data[3] = v.w;
            return out;
        }

        bool as_bool() const
        {
            u32 u = 0;
            std::memcpy(&u, &data[0], sizeof(u32));
            return u != 0u;
        }

        i32 as_i32() const
        {
            i32 v = 0;
            std::memcpy(&v, &data[0], sizeof(i32));
            return v;
        }

        u32 as_u32() const
        {
            u32 v = 0;
            std::memcpy(&v, &data[0], sizeof(u32));
            return v;
        }

        f32 as_f32() const
        {
            return data[0];
        }

        vec2 as_vec2() const
        {
            return {data[0], data[1]};
        }

        vec3 as_vec3() const
        {
            return {data[0], data[1], data[2]};
        }

        vec4 as_vec4() const
        {
            return {data[0], data[1], data[2], data[3]};
        }

        bool operator==(const graph_input_value& other) const
        {
            return std::memcmp(data, other.data, sizeof(data)) == 0;
        }
    };

    struct graph_input_desc
    {
        uuid id{};
        string name;
        node_primitive_kind kind{node_primitive_kind::f32};
        graph_input_hint hint{graph_input_hint::none};
        graph_input_value defaultValue{};
    };

    struct graph_input_override
    {
        uuid id{};
        graph_input_value value{};
    };
}
