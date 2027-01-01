#pragma once

#include <oblo/core/types.hpp>
#include <oblo/options/option_proxy.hpp>
#include <oblo/options/option_traits.hpp>

namespace oblo
{
    template <>
    struct option_traits<"r.gi.maxSurfels">
    {
        using type = u32;

        static constexpr option_descriptor descriptor{
            .kind = property_kind::u32,
            .id = "230f65b2-3049-455a-aefd-fee4a6567d75"_uuid,
            .name = "Max Surfels",
            .category = "Graphics/GI",
            .defaultValue = property_value_wrapper{1u << 18},
            .minValue = property_value_wrapper{1u},
        };
    };

    template <>
    struct option_traits<"r.gi.rayBudget">
    {
        using type = u32;

        static constexpr option_descriptor descriptor{
            .kind = property_kind::u32,
            .id = "d624c991-1f79-4c75-9c40-c342ee97be7e"_uuid,
            .name = "Ray Budget",
            .category = "Graphics/GI",
            .defaultValue = property_value_wrapper{1u << 19},
        };
    };

    template <>
    struct option_traits<"r.gi.gridCellSize">
    {
        using type = f32;

        static constexpr option_descriptor descriptor{
            .kind = property_kind::f32,
            .id = "7896ff6e-0291-4548-a113-83da75cda1cd"_uuid,
            .name = "Grid Cell Size",
            .category = "Graphics/GI",
            .defaultValue = property_value_wrapper{1.f},
            .minValue = property_value_wrapper{0.1f},
            .maxValue = property_value_wrapper{20.f},
        };
    };

    template <>
    struct option_traits<"r.gi.gridSizeX">
    {
        using type = f32;

        static constexpr option_descriptor descriptor{
            .kind = property_kind::f32,
            .id = "1aaa319e-7249-4dc3-9ca0-71adf65d9a32"_uuid,
            .name = "Grid Width",
            .category = "Graphics/GI",
            .defaultValue = property_value_wrapper{256.f},
            .minValue = property_value_wrapper{1.f},
            .maxValue = property_value_wrapper{1024.f},
        };
    };

    template <>
    struct option_traits<"r.gi.gridSizeY">
    {
        using type = f32;

        static constexpr option_descriptor descriptor{
            .kind = property_kind::f32,
            .id = "06201137-3847-4e16-a976-a68573f8fb20"_uuid,
            .name = "Grid Height",
            .category = "Graphics/GI",
            .defaultValue = property_value_wrapper{64.f},
            .minValue = property_value_wrapper{1.f},
            .maxValue = property_value_wrapper{1024.f},
        };
    };

    template <>
    struct option_traits<"r.gi.gridSizeZ">
    {
        using type = f32;

        static constexpr option_descriptor descriptor{
            .kind = property_kind::f32,
            .id = "fb03d98f-ad8d-4de3-b86d-c465fd3210d0"_uuid,
            .name = "Grid Depth",
            .category = "Graphics/GI",
            .defaultValue = property_value_wrapper{256.f},
            .minValue = property_value_wrapper{1.f},
            .maxValue = property_value_wrapper{1024.f},
        };
    };

    template <>
    struct option_traits<"r.gi.gridHashMapExponent">
    {
        using type = u32;

        static constexpr option_descriptor descriptor{
            .kind = property_kind::u32,
            .id = "df8172b3-c63f-488e-af11-d411551e16f1"_uuid,
            .name = "Grid Hash Map Exponent",
            .category = "Graphics/GI",
            .defaultValue = property_value_wrapper{20u},
            .minValue = property_value_wrapper{10u},
            .maxValue = property_value_wrapper{30u},
        };
    };

    template <>
    struct option_traits<"r.gi.multiplier">
    {
        using type = f32;

        static constexpr option_descriptor descriptor{
            .kind = property_kind::f32,
            .id = "a9e802d0-85cc-47f1-a6cb-26b53ced57db"_uuid,
            .name = "GI Multiplier",
            .category = "Graphics/GI",
            .defaultValue = property_value_wrapper{1.f},
            .minValue = property_value_wrapper{0.f},
            .maxValue = property_value_wrapper{1024.f},
        };
    };

    template <>
    struct option_traits<"r.gi.denoise">
    {
        using type = bool;

        static constexpr option_descriptor descriptor{
            .kind = property_kind::boolean,
            .id = "9d4e2a71-6b83-4c1f-a5e0-3f7c8b2d1a94"_uuid,
            .name = "NRD Denoise",
            .category = "Graphics/GI",
            .defaultValue = property_value_wrapper{true},
        };
    };

    template <>
    struct option_traits<"r.gi.halfRes">
    {
        using type = bool;

        static constexpr option_descriptor descriptor{
            .kind = property_kind::boolean,
            .id = "3c7b9f12-4a8e-4d21-b605-8e1f2c9a4d73"_uuid,
            .name = "Half Resolution",
            .category = "Graphics/GI",
            .defaultValue = property_value_wrapper{true},
        };
    };

    struct surfels_gi_options
    {
        option_proxy<"r.gi.maxSurfels"> maxSurfels;
        option_proxy<"r.gi.rayBudget"> rayBudget;
        option_proxy<"r.gi.gridCellSize"> gridCellSize;
        option_proxy<"r.gi.gridSizeX"> gridSizeX;
        option_proxy<"r.gi.gridSizeY"> gridSizeY;
        option_proxy<"r.gi.gridSizeZ"> gridSizeZ;
        option_proxy<"r.gi.gridHashMapExponent"> gridHashMapExponent;
        option_proxy<"r.gi.multiplier"> giMultiplier;
        option_proxy<"r.gi.denoise"> denoise;
        option_proxy<"r.gi.halfRes"> halfRes;
    };

    struct surfels_gi_config
    {
        u32 maxSurfels;
        u32 rayBudget;
        f32 gridCellSize;
        f32 gridSizeX;
        f32 gridSizeY;
        f32 gridSizeZ;
        u32 gridHashMapExponent;
        f32 multiplier;
        bool denoise;
        bool halfRes;
    };

    template <>
    struct option_traits<"r.rtao.bias">
    {
        using type = f32;

        static constexpr option_descriptor descriptor{
            .kind = property_kind::f32,
            .id = "505db10a-5c00-4f49-ab6a-7b6f34626c57"_uuid,
            .name = "Distance Bias",
            .category = "Graphics/RTAO",
            .defaultValue = property_value_wrapper{1e-2f},
            .minValue = property_value_wrapper{0.f},
            .maxValue = property_value_wrapper{1.f},
        };
    };

    template <>
    struct option_traits<"r.rtao.maxDistance">
    {
        using type = f32;

        static constexpr option_descriptor descriptor{
            .kind = property_kind::f32,
            .id = "19f4c130-879f-47f3-af3a-a4ad51d52856"_uuid,
            .name = "Max Distance",
            .category = "Graphics/RTAO",
            .defaultValue = property_value_wrapper{.5f},
            .minValue = property_value_wrapper{0.f},
            .maxValue = property_value_wrapper{1024.f},
        };
    };

    template <>
    struct option_traits<"r.rtao.maxHistoryWeight">
    {
        using type = f32;

        static constexpr option_descriptor descriptor{
            .kind = property_kind::f32,
            .id = "d0caee84-21e6-422f-8def-3153e42fc9a6"_uuid,
            .name = "Max History Weight",
            .category = "Graphics/RTAO",
            .defaultValue = property_value_wrapper{.92f},
            .minValue = property_value_wrapper{0.f},
            .maxValue = property_value_wrapper{1},
        };
    };

    template <>
    struct option_traits<"r.rtao.halfRes">
    {
        using type = bool;

        static constexpr option_descriptor descriptor{
            .kind = property_kind::boolean,
            .id = "6b50c4e8-3c8a-4e2f-9a1d-7f2e5d4c8b01"_uuid,
            .name = "Half Resolution",
            .category = "Graphics/RTAO",
            .defaultValue = property_value_wrapper{false},
        };
    };

    struct rtao_options
    {
        option_proxy<"r.rtao.bias"> bias;
        option_proxy<"r.rtao.maxDistance"> maxDistance;
        option_proxy<"r.rtao.maxHistoryWeight"> maxHistoryWeight;
        option_proxy<"r.rtao.halfRes"> halfRes;
    };

    struct rtao_config
    {
        f32 bias;
        f32 maxDistance;
        f32 maxHistoryWeight;
        bool halfRes;
    };

    template <>
    struct option_traits<"r.shadows.halfRes">
    {
        using type = bool;

        static constexpr option_descriptor descriptor{
            .kind = property_kind::boolean,
            .id = "a4d91f20-8e3b-4c7a-b512-0d6e9f3a2c44"_uuid,
            .name = "Half Resolution",
            .category = "Graphics/Shadows",
            .defaultValue = property_value_wrapper{false},
        };
    };

    template <>
    struct option_traits<"r.shadows.maxDistance">
    {
        using type = f32;

        static constexpr option_descriptor descriptor{
            .kind = property_kind::f32,
            .id = "c7e2b5a1-4f9d-4832-a610-3b8c7d1e5f92"_uuid,
            .name = "Max Distance (0 = Unlimited)",
            .category = "Graphics/Shadows",
            .defaultValue = property_value_wrapper{0.f},
            .minValue = property_value_wrapper{0.f},
            .maxValue = property_value_wrapper{10000.f},
        };
    };

    template <>
    struct option_traits<"r.shadows.maxStabilizedFrameNum">
    {
        using type = u32;

        static constexpr option_descriptor descriptor{
            .kind = property_kind::u32,
            .id = "b8c4e1f2-3d7a-4e90-9a1b-5c2d8f0e4a61"_uuid,
            .name = "Max Stabilized Frames",
            .category = "Graphics/Shadows",
            .defaultValue = property_value_wrapper{7u},
            .minValue = property_value_wrapper{0u},
            .maxValue = property_value_wrapper{7u},
        };
    };

    struct rtshadows_options
    {
        option_proxy<"r.shadows.halfRes"> halfRes;
        option_proxy<"r.shadows.maxDistance"> maxDistance;
        option_proxy<"r.shadows.maxStabilizedFrameNum"> maxStabilizedFrameNum;
    };

    struct rtshadows_config
    {
        bool halfRes;
        f32 maxDistance;
        u32 maxStabilizedFrameNum;
    };

    template <>
    struct option_traits<"r.nrd.splitScreen">
    {
        using type = f32;

        static constexpr option_descriptor descriptor{
            .kind = property_kind::f32,
            .id = "4bec313e-a26c-4471-94a6-f3741c659504"_uuid,
            .name = "Split Screen",
            .category = "Graphics/NRD",
            .defaultValue = property_value_wrapper{0.f},
            .minValue = property_value_wrapper{0.f},
            .maxValue = property_value_wrapper{1.f},
        };
    };

    template <>
    struct option_traits<"r.nrd.enableAntiFirefly">
    {
        using type = bool;

        static constexpr option_descriptor descriptor{
            .kind = property_kind::boolean,
            .id = "7d2f9b14-5c81-4e6a-9b3f-2a6d8e1c4f05"_uuid,
            .name = "Enable Anti-Firefly",
            .category = "Graphics/NRD",
            .defaultValue = property_value_wrapper{true},
        };
    };

    template <>
    struct option_traits<"r.nrd.diffusePrepassBlurRadius">
    {
        using type = f32;

        static constexpr option_descriptor descriptor{
            .kind = property_kind::f32,
            .id = "3a6c1e82-9d44-4b70-a5e1-8f2c4d9b6e11"_uuid,
            .name = "Diffuse Prepass Blur Radius",
            .category = "Graphics/NRD",
            .defaultValue = property_value_wrapper{0.f},
            .minValue = property_value_wrapper{0.f},
            .maxValue = property_value_wrapper{60.f},
        };
    };

    template <>
    struct option_traits<"r.nrd.specularPrepassBlurRadius">
    {
        using type = f32;

        static constexpr option_descriptor descriptor{
            .kind = property_kind::f32,
            .id = "5c8e2a94-7b13-4d62-8e4f-1a9d3c7b5e22"_uuid,
            .name = "Specular Prepass Blur Radius",
            .category = "Graphics/NRD",
            .defaultValue = property_value_wrapper{30.f},
            .minValue = property_value_wrapper{0.f},
            .maxValue = property_value_wrapper{60.f},
        };
    };

    struct nrd_options
    {
        option_proxy<"r.nrd.splitScreen"> splitScreen;
        option_proxy<"r.nrd.enableAntiFirefly"> enableAntiFirefly;
        option_proxy<"r.nrd.diffusePrepassBlurRadius"> diffusePrepassBlurRadius;
        option_proxy<"r.nrd.specularPrepassBlurRadius"> specularPrepassBlurRadius;
    };

    struct nrd_config
    {
        f32 splitScreen;
        bool enableAntiFirefly;
        f32 diffusePrepassBlurRadius;
        f32 specularPrepassBlurRadius;
    };

    template <>
    struct option_traits<"r.tonemap.exposure">
    {
        using type = f32;

        static constexpr option_descriptor descriptor{
            .kind = property_kind::f32,
            .id = "9d4e2a17-6b3c-4f82-8e51-2a7c9d4b6e30"_uuid,
            .name = "Exposure",
            .category = "Graphics/Tone Mapping",
            .defaultValue = property_value_wrapper{1.f},
            .minValue = property_value_wrapper{0.f},
            .maxValue = property_value_wrapper{16.f},
        };
    };

    struct tone_mapping_options
    {
        option_proxy<"r.tonemap.exposure"> exposure;
    };

    struct tone_mapping_config
    {
        f32 exposure;
    };

    template <>
    struct option_traits<"r.reflections.halfRes">
    {
        using type = bool;

        static constexpr option_descriptor descriptor{
            .kind = property_kind::boolean,
            .id = "4a8e2c19-7b51-4d30-9f62-1c8e5a7b3d21"_uuid,
            .name = "Half Resolution",
            .category = "Graphics/Reflections",
            .defaultValue = property_value_wrapper{true},
        };
    };

    template <>
    struct option_traits<"r.reflections.roughnessThreshold">
    {
        using type = f32;

        static constexpr option_descriptor descriptor{
            .kind = property_kind::f32,
            .id = "6c9f1d28-3a42-4e71-8b50-2d9f6c8a4e32"_uuid,
            .name = "Roughness Threshold",
            .category = "Graphics/Reflections",
            .defaultValue = property_value_wrapper{0.55f},
            .minValue = property_value_wrapper{0.f},
            .maxValue = property_value_wrapper{1.f},
        };
    };

    template <>
    struct option_traits<"r.reflections.maxDistance">
    {
        using type = f32;

        static constexpr option_descriptor descriptor{
            .kind = property_kind::f32,
            .id = "8e1a3f47-5c63-4a92-9d71-3e1a7d9b5f43"_uuid,
            .name = "Max Distance",
            .category = "Graphics/Reflections",
            .defaultValue = property_value_wrapper{40.f},
            .minValue = property_value_wrapper{1.f},
            .maxValue = property_value_wrapper{200.f},
        };
    };

    struct reflections_options
    {
        option_proxy<"r.reflections.halfRes"> halfRes;
        option_proxy<"r.reflections.roughnessThreshold"> roughnessThreshold;
        option_proxy<"r.reflections.maxDistance"> maxDistance;
    };

    struct reflections_config
    {
        bool halfRes;
        f32 roughnessThreshold;
        f32 maxDistance;
    };

    template <>
    struct option_traits<"r.refraction.enabled">
    {
        using type = bool;

        static constexpr option_descriptor descriptor{
            .kind = property_kind::boolean,
            .id = "1b4c6e85-2d74-4f13-8e92-4f2b8e1c6a54"_uuid,
            .name = "Enabled",
            .category = "Graphics/Refraction",
            .defaultValue = property_value_wrapper{true},
        };
    };

    template <>
    struct option_traits<"r.refraction.dispersion">
    {
        using type = bool;

        static constexpr option_descriptor descriptor{
            .kind = property_kind::boolean,
            .id = "3d6e8a96-4f85-4a24-9f13-5a3c9f2d7b65"_uuid,
            .name = "Chromatic Dispersion (3x Rays)",
            .category = "Graphics/Refraction",
            .defaultValue = property_value_wrapper{false},
        };
    };

    template <>
    struct option_traits<"r.refraction.surfelGI">
    {
        using type = bool;

        static constexpr option_descriptor descriptor{
            .kind = property_kind::boolean,
            .id = "5f8a1c27-6a96-4b35-8a24-6b4d1a3e8c76"_uuid,
            .name = "Surfel GI on Hit",
            .category = "Graphics/Refraction",
            .defaultValue = property_value_wrapper{true},
        };
    };

    struct refraction_options
    {
        option_proxy<"r.refraction.enabled"> enabled;
        option_proxy<"r.refraction.dispersion"> dispersion;
        option_proxy<"r.refraction.surfelGI"> surfelGI;
    };

    struct refraction_config
    {
        bool enabled;
        bool dispersion;
        bool surfelGI;
    };

    template <>
    struct option_traits<"r.sss.enabled">
    {
        using type = bool;

        static constexpr option_descriptor descriptor{
            .kind = property_kind::boolean,
            .id = "7a1c3e48-8b17-4c46-9b35-7c5e2b4f9d87"_uuid,
            .name = "Enabled",
            .category = "Graphics/SSS",
            .defaultValue = property_value_wrapper{true},
        };
    };

    struct sss_options
    {
        option_proxy<"r.sss.enabled"> enabled;
    };

    struct sss_config
    {
        bool enabled;
    };

    template <>
    struct option_traits<"r.fog.surfelGI">
    {
        using type = bool;

        static constexpr option_descriptor descriptor{
            .kind = property_kind::boolean,
            .id = "9b2d4f51-3c68-4a72-8e14-5d7a9c3b1e20"_uuid,
            .name = "Surfel GI",
            .category = "Graphics/Fog",
            .defaultValue = property_value_wrapper{true},
        };
    };

    template <>
    struct option_traits<"r.fog.shadows">
    {
        using type = bool;

        static constexpr option_descriptor descriptor{
            .kind = property_kind::boolean,
            .id = "4e7c1a83-5f29-4b64-9d32-8a6e2c4f7b15"_uuid,
            .name = "Shadows",
            .category = "Graphics/Fog",
            .defaultValue = property_value_wrapper{true},
        };
    };

    template <>
    struct option_traits<"r.fog.historyWeight">
    {
        using type = f32;

        static constexpr option_descriptor descriptor{
            .kind = property_kind::f32,
            .id = "2a6f8c39-7d41-4e95-b103-6c4d8e2a9f57"_uuid,
            .name = "Temporal Blend",
            .category = "Graphics/Fog",
            .defaultValue = property_value_wrapper{0.8f},
            .minValue = property_value_wrapper{0.f},
            .maxValue = property_value_wrapper{0.98f},
        };
    };

    struct fog_options
    {
        option_proxy<"r.fog.surfelGI"> surfelGI;
        option_proxy<"r.fog.shadows"> shadows;
        option_proxy<"r.fog.historyWeight"> historyWeight;
    };

    struct fog_config
    {
        bool surfelGI;
        bool shadows;
        f32 historyWeight;
    };
}