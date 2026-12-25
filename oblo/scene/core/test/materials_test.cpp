#include <gtest/gtest.h>

#include <oblo/core/filesystem/filesystem.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/math/vec3.hpp>
#include <oblo/properties/property_kind.hpp>
#include <oblo/properties/serialization/data_document.hpp>
#include <oblo/resource/resource_ref.hpp>
#include <oblo/scene/resources/material.hpp>
#include <oblo/scene/resources/pbr_properties.hpp>

namespace oblo
{
    namespace
    {
        void clear_directory(cstring_view path)
        {
            filesystem::remove_all(path).assert_value();
        }
    }

    TEST(materials, serialization)
    {
        constexpr cstring_view testDir{"./test/materials_serialization/"};
        clear_directory(testDir);

        filesystem::create_directories(testDir).assert_value();

        constexpr vec3 albedo{.25f, .5f, .1f};
        constexpr f32 roughness{.7f};
        constexpr f32 metalness{.3f};

        constexpr resource_ref<texture> albedoTexture{
            .id = uuid::parse("6dce4d17-5354-4b1c-a05a-d2547966dbb9").value_or({})};

        constexpr resource_ref<texture> mrTexture{
            .id = uuid::parse("ea53dc3a-742e-402c-a9ff-dd027b8c04dd").value_or({})};

        ASSERT_FALSE(albedoTexture.id.is_nil());
        ASSERT_FALSE(mrTexture.id.is_nil());

        {
            material m;

            m.set_property(pbr::Albedo, albedo);
            m.set_property(pbr::Roughness, roughness);
            m.set_property(pbr::Metalness, metalness);
            m.set_property(pbr::AlbedoTexture, albedoTexture);
            m.set_property(pbr::MetalnessRoughnessTexture, mrTexture);

            ASSERT_TRUE(m.save(string_builder{}.append(testDir).append_path("material.json")));
        }

        {
            material m;

            ASSERT_TRUE(m.load(string_builder{}.append(testDir).append_path("material.json")));
            auto* const albedoProperty = m.get_property(pbr::Albedo);
            ASSERT_TRUE(albedoProperty);

            auto* const roughnessProperty = m.get_property(pbr::Roughness);
            ASSERT_TRUE(roughnessProperty);

            auto* const metalnessProperty = m.get_property(pbr::Metalness);
            ASSERT_TRUE(metalnessProperty);

            auto* const albedoTextureProperty = m.get_property(pbr::AlbedoTexture);
            ASSERT_TRUE(albedoTextureProperty);

            auto* const mrTextureProperty = m.get_property(pbr::MetalnessRoughnessTexture);
            ASSERT_TRUE(mrTextureProperty);

            const auto rAlbedo = albedoProperty->as<vec3>();
            const auto rRoughness = roughnessProperty->as<f32>();
            const auto rMetalness = metalnessProperty->as<f32>();
            const auto rAlbedoTexture = albedoTextureProperty->as<resource_ref<texture>>();
            const auto rMrTextureTexture = mrTextureProperty->as<resource_ref<texture>>();

            ASSERT_TRUE(rAlbedo);
            ASSERT_TRUE(rRoughness);
            ASSERT_TRUE(rMetalness);
            ASSERT_TRUE(rAlbedoTexture);
            ASSERT_TRUE(rMrTextureTexture);

            constexpr f32 Tollerance{.0001f};

            ASSERT_NEAR(albedo.x, rAlbedo->x, Tollerance);
            ASSERT_NEAR(albedo.y, rAlbedo->y, Tollerance);
            ASSERT_NEAR(albedo.z, rAlbedo->z, Tollerance);

            ASSERT_NEAR(roughness, *rRoughness, Tollerance);
            ASSERT_NEAR(metalness, *rMetalness, Tollerance);

            ASSERT_EQ(rAlbedoTexture->id, albedoTexture.id);
            ASSERT_EQ(rMrTextureTexture->id, mrTexture.id);
        }
    }

    TEST(materials, linear_color_tag_preserved)
    {
        constexpr cstring_view testDir{"./test/materials_linear_color/"};
        clear_directory(testDir);
        filesystem::create_directories(testDir).assert_value();

        const auto path = string_builder{}.append(testDir).append_path("material.json");

        {
            material m;
            m.set_property<material_type_tag::linear_color>(pbr::Albedo, vec3{0.2f, 0.4f, 0.8f});
            ASSERT_TRUE(m.save(path));
        }

        {
            material m;
            ASSERT_TRUE(m.load(path));

            const auto* prop = m.get_property(pbr::Albedo);
            ASSERT_TRUE(prop);
            EXPECT_EQ(prop->type, material_property_type::linear_color_rgb_f32);

            const auto v = prop->as<vec3>();
            ASSERT_TRUE(v);
            EXPECT_NEAR(v->x, 0.2f, 0.0001f);
            EXPECT_NEAR(v->y, 0.4f, 0.0001f);
            EXPECT_NEAR(v->z, 0.8f, 0.0001f);
        }
    }

    TEST(materials, apply_patch_sparse_and_type_validation)
    {
        material m;
        m.set_property<material_type_tag::linear_color>(pbr::Albedo, vec3{1.f, 0.f, 0.f});
        m.set_property(pbr::Roughness, 0.8f);
        m.set_property(pbr::Metalness, 0.1f);

        data_document patch;
        patch.init();
        const u32 props = patch.child_object(patch.get_root(), "properties"_hsv);

        // Override existing f32 property (typeless value)
        {
            const f32 v = 0.25f;
            patch.child_value(props, pbr::Roughness, property_kind::f32, as_bytes(span{&v, 1}));
        }

        // Add previously unset PBR property (Sponza curtain/plant use case)
        {
            const f32 v = 0.65f;
            patch.child_value(props, pbr::SubsurfaceWeight, property_kind::f32, as_bytes(span{&v, 1}));
        }

        // Add linear color property as a clean 3-element array
        {
            const u32 arr = patch.child_array(props, pbr::SubsurfaceColor);
            const f32 c[3]{0.9f, 0.4f, 0.2f};
            patch.make_value(patch.array_push_back(arr), property_kind::f32, as_bytes(span{&c[0], 1}));
            patch.make_value(patch.array_push_back(arr), property_kind::f32, as_bytes(span{&c[1], 1}));
            patch.make_value(patch.array_push_back(arr), property_kind::f32, as_bytes(span{&c[2], 1}));
        }

        // Type mismatch on Metalness (base is f32, patch provides array) -> should skip with warning
        {
            const u32 arr = patch.child_array(props, pbr::Metalness);
            const f32 c[3]{1.f, 2.f, 3.f};
            patch.make_value(patch.array_push_back(arr), property_kind::f32, as_bytes(span{&c[0], 1}));
            patch.make_value(patch.array_push_back(arr), property_kind::f32, as_bytes(span{&c[1], 1}));
            patch.make_value(patch.array_push_back(arr), property_kind::f32, as_bytes(span{&c[2], 1}));
        }

        ASSERT_TRUE(m.apply_patch(patch));

        // Untouched base property preserved
        ASSERT_TRUE(m.get_property(pbr::Albedo));
        EXPECT_EQ(m.get_property(pbr::Albedo)->type, material_property_type::linear_color_rgb_f32);
        EXPECT_NEAR(m.get_property(pbr::Albedo)->as<vec3>()->x, 1.f, 0.0001f);

        // Overridden property updated
        EXPECT_NEAR(*m.get_property(pbr::Roughness)->as<f32>(), 0.25f, 0.0001f);

        // Added properties present with exact types
        ASSERT_TRUE(m.get_property(pbr::SubsurfaceWeight));
        EXPECT_NEAR(*m.get_property(pbr::SubsurfaceWeight)->as<f32>(), 0.65f, 0.0001f);

        ASSERT_TRUE(m.get_property(pbr::SubsurfaceColor));
        EXPECT_EQ(m.get_property(pbr::SubsurfaceColor)->type, material_property_type::linear_color_rgb_f32);
        EXPECT_NEAR(m.get_property(pbr::SubsurfaceColor)->as<vec3>()->y, 0.4f, 0.0001f);

        // Mismatched property skipped and base value preserved
        EXPECT_EQ(m.get_property(pbr::Metalness)->type, material_property_type::f32);
        EXPECT_NEAR(*m.get_property(pbr::Metalness)->as<f32>(), 0.1f, 0.0001f);
    }

    TEST(materials, save_patch_round_trip)
    {
        material edited;
        edited.set_property(pbr::Roughness, 0.35f);
        edited.set_property(pbr::SubsurfaceWeight, 0.5f);
        edited.set_property<material_type_tag::linear_color>(pbr::SubsurfaceColor, vec3{0.2f, 0.8f, 0.3f});

        const hashed_string_view keys[]{pbr::Roughness, pbr::SubsurfaceWeight, pbr::SubsurfaceColor};
        data_document patch;
        ASSERT_TRUE(edited.save_patch(patch, keys));

        material base;
        base.set_property(pbr::Roughness, 0.9f);
        base.set_property(pbr::Metalness, 0.2f);
        ASSERT_TRUE(base.apply_patch(patch));

        EXPECT_NEAR(*base.get_property(pbr::Roughness)->as<f32>(), 0.35f, 0.0001f);
        EXPECT_NEAR(*base.get_property(pbr::Metalness)->as<f32>(), 0.2f, 0.0001f);
        EXPECT_NEAR(*base.get_property(pbr::SubsurfaceWeight)->as<f32>(), 0.5f, 0.0001f);
        EXPECT_EQ(base.get_property(pbr::SubsurfaceColor)->type, material_property_type::linear_color_rgb_f32);
        EXPECT_NEAR(base.get_property(pbr::SubsurfaceColor)->as<vec3>()->y, 0.8f, 0.0001f);
    }
}