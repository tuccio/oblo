#pragma once

#include <oblo/core/string/hashed_string_view.hpp>
#include <oblo/math/vec3.hpp>
#include <oblo/resource/resource_ref.hpp>
#include <oblo/scene/resources/material.hpp>

namespace oblo
{
    struct material_property_descriptor
    {
        hashed_string_view name;
        material_property_type type;
        material_data_storage defaultValue;
    };
}

namespace oblo::pbr
{
    constexpr auto Albedo{"Albedo"_hsv};
    constexpr auto AlbedoTexture{"Albedo Texture"_hsv};
    constexpr auto Roughness{"Roughness"_hsv};
    constexpr auto Metalness{"Metalness"_hsv};
    constexpr auto MetalnessRoughnessTexture{"Metalness/Roughness Texture"_hsv};
    constexpr auto Emissive{"Emissive"_hsv};
    constexpr auto EmissiveMultiplier{"Emissive Multiplier"_hsv};
    constexpr auto EmissiveTexture{"Emissive Texture"_hsv};
    constexpr auto NormalMapTexture{"Normal Map Texture"_hsv};
    constexpr auto IndexOfRefraction{"Index Of Refraction"_hsv};
    constexpr auto AlphaCutoff{"Alpha Cutoff"_hsv};
    constexpr auto CoatWeight{"Coat Weight"_hsv};
    constexpr auto CoatRoughness{"Coat Roughness"_hsv};
    constexpr auto CoatColor{"Coat Color"_hsv};
    constexpr auto CoatIOR{"Coat IOR"_hsv};
    constexpr auto CoatDarkening{"Coat Darkening"_hsv};
    constexpr auto FuzzWeight{"Fuzz Weight"_hsv};
    constexpr auto FuzzColor{"Fuzz Color"_hsv};
    constexpr auto FuzzRoughness{"Fuzz Roughness"_hsv};
    constexpr auto ThinFilmWeight{"Thin Film Weight"_hsv};
    constexpr auto ThinFilmThickness{"Thin Film Thickness"_hsv};
    constexpr auto ThinFilmIOR{"Thin Film IOR"_hsv};
    constexpr auto SubsurfaceWeight{"Subsurface Weight"_hsv};
    constexpr auto SubsurfaceColor{"Subsurface Color"_hsv};
    constexpr auto SubsurfaceRadius{"Subsurface Radius"_hsv};
    constexpr auto SubsurfaceThickness{"Subsurface Thickness"_hsv};
    constexpr auto TransmissionWeight{"Transmission Weight"_hsv};

    struct properties
    {
        material_property_descriptor albedo{
            .name = Albedo,
            .type = material_property_type::linear_color_rgb_f32,
            .defaultValue = make_material_data_storage(vec3::splat(1.f)),
        };

        material_property_descriptor albedoTexture{
            .name = AlbedoTexture,
            .type = material_property_type::texture,
            .defaultValue = make_material_data_storage(resource_ref<texture>{}),
        };

        material_property_descriptor roughness{
            .name = Roughness,
            .type = material_property_type::f32,
            .defaultValue = make_material_data_storage(1.f),
        };

        material_property_descriptor metalness{
            .name = Metalness,
            .type = material_property_type::f32,
            .defaultValue = make_material_data_storage(0.f),
        };

        material_property_descriptor metalnessRoughnessTexture{
            .name = MetalnessRoughnessTexture,
            .type = material_property_type::texture,
            .defaultValue = make_material_data_storage(resource_ref<texture>{}),
        };

        material_property_descriptor emissive{
            .name = Emissive,
            .type = material_property_type::linear_color_rgb_f32,
            .defaultValue = make_material_data_storage(vec3::splat(0.f)),
        };

        material_property_descriptor emissiveMultiplier{
            .name = EmissiveMultiplier,
            .type = material_property_type::f32,
            .defaultValue = make_material_data_storage(1.f),
        };

        material_property_descriptor emissiveTexture{
            .name = EmissiveTexture,
            .type = material_property_type::texture,
            .defaultValue = make_material_data_storage(resource_ref<texture>{}),
        };

        material_property_descriptor normalMapTexture{
            .name = NormalMapTexture,
            .type = material_property_type::texture,
            .defaultValue = make_material_data_storage(resource_ref<texture>{}),
        };

        material_property_descriptor indexOfRefraction{
            .name = IndexOfRefraction,
            .type = material_property_type::f32,
            .defaultValue = make_material_data_storage(1.5f),
        };

        material_property_descriptor alphaCutoff{
            .name = AlphaCutoff,
            .type = material_property_type::f32,
            .defaultValue = make_material_data_storage(0.f),
        };

        material_property_descriptor coatWeight{
            .name = CoatWeight,
            .type = material_property_type::f32,
            .defaultValue = make_material_data_storage(0.f),
        };

        material_property_descriptor coatRoughness{
            .name = CoatRoughness,
            .type = material_property_type::f32,
            .defaultValue = make_material_data_storage(0.03f),
        };

        material_property_descriptor coatIOR{
            .name = CoatIOR,
            .type = material_property_type::f32,
            .defaultValue = make_material_data_storage(1.5f),
        };

        material_property_descriptor coatDarkening{
            .name = CoatDarkening,
            .type = material_property_type::f32,
            .defaultValue = make_material_data_storage(1.f),
        };

        material_property_descriptor coatColor{
            .name = CoatColor,
            .type = material_property_type::linear_color_rgb_f32,
            .defaultValue = make_material_data_storage(vec3::splat(1.f)),
        };

        material_property_descriptor fuzzWeight{
            .name = FuzzWeight,
            .type = material_property_type::f32,
            .defaultValue = make_material_data_storage(0.f),
        };

        material_property_descriptor fuzzColor{
            .name = FuzzColor,
            .type = material_property_type::linear_color_rgb_f32,
            .defaultValue = make_material_data_storage(vec3::splat(1.f)),
        };

        material_property_descriptor fuzzRoughness{
            .name = FuzzRoughness,
            .type = material_property_type::f32,
            .defaultValue = make_material_data_storage(0.5f),
        };

        material_property_descriptor thinFilmWeight{
            .name = ThinFilmWeight,
            .type = material_property_type::f32,
            .defaultValue = make_material_data_storage(0.f),
        };

        material_property_descriptor thinFilmThickness{
            .name = ThinFilmThickness,
            .type = material_property_type::f32,
            .defaultValue = make_material_data_storage(0.5f),
        };

        material_property_descriptor thinFilmIOR{
            .name = ThinFilmIOR,
            .type = material_property_type::f32,
            .defaultValue = make_material_data_storage(1.5f),
        };

        material_property_descriptor subsurfaceWeight{
            .name = SubsurfaceWeight,
            .type = material_property_type::f32,
            .defaultValue = make_material_data_storage(0.f),
        };

        material_property_descriptor subsurfaceColor{
            .name = SubsurfaceColor,
            .type = material_property_type::linear_color_rgb_f32,
            .defaultValue = make_material_data_storage(vec3{1.f, 0.45f, 0.3f}),
        };

        material_property_descriptor subsurfaceRadius{
            .name = SubsurfaceRadius,
            .type = material_property_type::f32,
            .defaultValue = make_material_data_storage(0.02f),
        };

        material_property_descriptor subsurfaceThickness{
            .name = SubsurfaceThickness,
            .type = material_property_type::f32,
            .defaultValue = make_material_data_storage(0.5f),
        };

        material_property_descriptor transmissionWeight{
            .name = TransmissionWeight,
            .type = material_property_type::f32,
            .defaultValue = make_material_data_storage(0.f),
        };
    };
}