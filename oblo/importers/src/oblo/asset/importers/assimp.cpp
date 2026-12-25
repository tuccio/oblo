#include <oblo/asset/importers/assimp.hpp>

#include <oblo/asset/import/import_artifact.hpp>
#include <oblo/asset/import/import_context.hpp>
#include <oblo/asset/importers/image_processing.hpp>
#include <oblo/asset/processing/mesh_processing.hpp>
#include <oblo/asset/processing/texture_processing.hpp>
#include <oblo/core/buffered_array.hpp>
#include <oblo/core/data_format.hpp>
#include <oblo/core/dynamic_array.hpp>
#include <oblo/core/filesystem/file.hpp>
#include <oblo/core/filesystem/filesystem.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/graphics/components/mesh_component.hpp>
#include <oblo/log/log.hpp>
#include <oblo/math/color.hpp>
#include <oblo/math/power_of_two.hpp>
#include <oblo/math/quaternion.hpp>
#include <oblo/math/vec2.hpp>
#include <oblo/math/vec3.hpp>
#include <oblo/properties/property_kind.hpp>
#include <oblo/scene/resources/entity_hierarchy.hpp>
#include <oblo/scene/resources/material.hpp>
#include <oblo/scene/resources/mesh.hpp>
#include <oblo/scene/resources/pbr_properties.hpp>
#include <oblo/scene/resources/texture.hpp>
#include <oblo/scene/resources/texture_format.hpp>
#include <oblo/scene/serialization/entity_hierarchy_serialization_context.hpp>
#include <oblo/scene/serialization/mesh_file.hpp>
#include <oblo/scene/utility/ecs_utility.hpp>
#include <oblo/thread/parallel_for.hpp>

#include <assimp/Importer.hpp>
#include <assimp/postprocess.h>
#include <assimp/scene.h>
#include <stb_image.h>

namespace oblo::importers
{
    namespace
    {
        constexpr u32 InvalidTextureIndex = ~u32{};

        struct assimp_import_hierarchy
        {
            u32 nodeIndex;
        };

        struct assimp_import_mesh
        {
            u32 meshIndex;
            u32 nodeIndex;
        };

        struct assimp_import_sub_texture
        {
            string key;
            usize subImportIndex;
            uuid id;
            bool isCutout{};
            bool checkedCutout{};
        };

        struct assimp_import_merged_mr_texture
        {
            string metalnessSource;
            string roughnessSource;
            u32 nodeIndex;
            uuid id;
        };

        struct assimp_import_merged_albedo_texture
        {
            string albedoSource;
            string opacitySource;
            f32 alphaCutoff{0.5f};
            u32 nodeIndex;
            uuid id;
        };

        struct assimp_import_material
        {
            u32 nodeIndex;
            u32 albedoSubTexture{InvalidTextureIndex};
            u32 normalSubTexture{InvalidTextureIndex};
            u32 emissiveSubTexture{InvalidTextureIndex};
            u32 mrSubTexture{InvalidTextureIndex};
            u32 mergedMrTexture{InvalidTextureIndex};
            u32 mergedAlbedoTexture{InvalidTextureIndex};
        };

        using stbi_ptr = std::unique_ptr<u8[], decltype([](u8* ptr) { stbi_image_free(ptr); })>;

        struct loaded_image_r8
        {
            stbi_ptr pixels;
            u32 width{};
            u32 height{};
            u32 channels{};
        };

        string get_material_texture_path(
            const aiMaterial* mat, aiTextureType primary, aiTextureType fallback = aiTextureType_NONE)
        {
            aiString path;

            if (mat->GetTexture(primary, 0, &path) == AI_SUCCESS && path.length > 0)
            {
                return string{path.C_Str()};
            }

            if (fallback != aiTextureType_NONE && mat->GetTexture(fallback, 0, &path) == AI_SUCCESS && path.length > 0)
            {
                return string{path.C_Str()};
            }

            return {};
        }

        string resolve_external_texture_path(string_view sourceFileDir, string_view rawPath)
        {
            if (filesystem::exists(rawPath).value_or(false))
            {
                return string{rawPath};
            }

            string_builder sb;
            sb.append(sourceFileDir).append_path(rawPath);
            return sb.as<string>();
        }

        bool load_grayscale_source(
            const aiScene* scene, string_view sourceFileDir, const string& rawPath, loaded_image_r8& out)
        {
            if (rawPath.empty())
            {
                return false;
            }

            int w{};
            int h{};
            int channels{};

            if (const aiTexture* embedded = scene->GetEmbeddedTexture(rawPath.c_str()))
            {
                if (embedded->mHeight == 0)
                {
                    stbi_ptr data{stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(embedded->pcData),
                        int(embedded->mWidth),
                        &w,
                        &h,
                        &channels,
                        STBI_default)};

                    if (!data || w <= 0 || h <= 0 || channels <= 0)
                    {
                        return false;
                    }

                    out = {
                        .pixels = std::move(data),
                        .width = u32(w),
                        .height = u32(h),
                        .channels = u32(channels),
                    };

                    return true;
                }

                // Uncompressed embedded aiTexel (BGRA8888)
                const u32 pixelCount = embedded->mWidth * embedded->mHeight;
                stbi_ptr data{static_cast<u8*>(malloc(pixelCount))};

                if (!data)
                {
                    return false;
                }

                for (u32 i = 0; i < pixelCount; ++i)
                {
                    data[i] = embedded->pcData[i].r;
                }

                out = {
                    .pixels = std::move(data),
                    .width = embedded->mWidth,
                    .height = embedded->mHeight,
                    .channels = 1,
                };

                return true;
            }

            const string resolved = resolve_external_texture_path(sourceFileDir, rawPath);
            stbi_ptr data{stbi_load(resolved.c_str(), &w, &h, &channels, STBI_default)};

            if (!data || w <= 0 || h <= 0 || channels <= 0)
            {
                log::error("Failed to load texture {}", resolved);
                return false;
            }

            out = {
                .pixels = std::move(data),
                .width = u32(w),
                .height = u32(h),
                .channels = u32(channels),
            };

            return true;
        }

        bool build_merged_mr_texture(texture& out, const loaded_image_r8* metal, const loaded_image_r8* rough)
        {
            const u32 width = max(metal ? metal->width : 0u, rough ? rough->width : 0u);
            const u32 height = max(metal ? metal->height : 0u, rough ? rough->height : 0u);

            if (width == 0 || height == 0)
            {
                return false;
            }

            const u32 numLevels = max(1u, log2_round_down_power_of_two(min(width, height)));

            if (!out.allocate({
                    .vkFormat = texture_format::r8g8_unorm,
                    .width = width,
                    .height = height,
                    .depth = 1,
                    .dimensions = 2,
                    .numLevels = numLevels,
                    .numLayers = 1,
                    .numFaces = 1,
                    .isArray = false,
                }))
            {
                return false;
            }

            using namespace image_processing;

            const image_view_rg<u8> mip0{out.get_data(0, 0, 0), width, height};

            parallel_for_each_pixel(mip0,
                [metal, rough, width, height](u32 i, u32 j, image_view_rg<u8>::pixel_view pixel)
                {
                    if (metal)
                    {
                        const u32 mr = (i * metal->height) / height;
                        const u32 mc = (j * metal->width) / width;
                        pixel[0] = metal->pixels[(mr * metal->width + mc) * metal->channels];
                    }
                    else
                    {
                        pixel[0] = u8{0xffu};
                    }

                    if (rough)
                    {
                        const u32 rr = (i * rough->height) / height;
                        const u32 rc = (j * rough->width) / width;
                        pixel[1] = rough->pixels[(rr * rough->width + rc) * rough->channels];
                    }
                    else
                    {
                        pixel[1] = u8{0xffu};
                    }
                });

            for (u32 mipLevel = 1; mipLevel < numLevels; ++mipLevel)
            {
                const span<const byte> previous = out.get_data(mipLevel - 1, 0, 0);
                const span<byte> current = out.get_data(mipLevel, 0, 0);

                const u32 prevMipWidth = width >> (mipLevel - 1);
                const u32 prevMipHeight = height >> (mipLevel - 1);

                const u32 mipWidth = width >> mipLevel;
                const u32 mipHeight = height >> mipLevel;

                parallel_for_each_pixel(image_view_rg<u8>{current, mipWidth, mipHeight},
                    box_filter_2x2{
                        linear_color_tag{},
                        image_view_rg<const u8>{previous, prevMipWidth, prevMipHeight},
                    });
            }

            return true;
        }

        bool load_rgba_source(const aiScene* scene, string_view sourceFileDir, const string& rawPath, loaded_image_r8& out)
        {
            if (rawPath.empty())
            {
                return false;
            }

            int w{};
            int h{};
            int channels{};

            if (const aiTexture* embedded = scene->GetEmbeddedTexture(rawPath.c_str()))
            {
                if (embedded->mHeight == 0)
                {
                    stbi_ptr data{stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(embedded->pcData),
                        int(embedded->mWidth),
                        &w,
                        &h,
                        &channels,
                        STBI_rgb_alpha)};

                    if (!data || w <= 0 || h <= 0)
                    {
                        return false;
                    }

                    out = {
                        .pixels = std::move(data),
                        .width = u32(w),
                        .height = u32(h),
                        .channels = 4,
                    };

                    return true;
                }

                // Uncompressed embedded aiTexel (BGRA8888)
                const u32 pixelCount = embedded->mWidth * embedded->mHeight;
                stbi_ptr data{static_cast<u8*>(malloc(usize(pixelCount) * 4u))};

                if (!data)
                {
                    return false;
                }

                for (u32 i = 0; i < pixelCount; ++i)
                {
                    data[usize(i) * 4u + 0u] = embedded->pcData[i].r;
                    data[usize(i) * 4u + 1u] = embedded->pcData[i].g;
                    data[usize(i) * 4u + 2u] = embedded->pcData[i].b;
                    data[usize(i) * 4u + 3u] = embedded->pcData[i].a;
                }

                out = {
                    .pixels = std::move(data),
                    .width = embedded->mWidth,
                    .height = embedded->mHeight,
                    .channels = 4,
                };

                return true;
            }

            const string resolved = resolve_external_texture_path(sourceFileDir, rawPath);
            stbi_ptr data{stbi_load(resolved.c_str(), &w, &h, &channels, STBI_rgb_alpha)};

            if (!data || w <= 0 || h <= 0)
            {
                log::error("Failed to load texture {}", resolved);
                return false;
            }

            out = {
                .pixels = std::move(data),
                .width = u32(w),
                .height = u32(h),
                .channels = 4,
            };

            return true;
        }

        bool build_merged_albedo_opacity_texture(
            texture& out, const loaded_image_r8& albedo, const loaded_image_r8& opacity, f32 alphaCutoff)
        {
            const u32 width = max(albedo.width, opacity.width);
            const u32 height = max(albedo.height, opacity.height);

            if (width == 0 || height == 0)
            {
                return false;
            }

            const u32 numLevels = max(1u, log2_round_down_power_of_two(min(width, height)));

            if (!out.allocate({
                    .vkFormat = texture_format::r8g8b8a8_unorm,
                    .width = width,
                    .height = height,
                    .depth = 1,
                    .dimensions = 2,
                    .numLevels = numLevels,
                    .numLayers = 1,
                    .numFaces = 1,
                    .isArray = false,
                }))
            {
                return false;
            }

            using namespace image_processing;

            const image_view_rgba<u8> mip0{out.get_data(0, 0, 0), width, height};

            parallel_for_each_pixel(mip0,
                [&albedo, &opacity, width, height](u32 i, u32 j, image_view_rgba<u8>::pixel_view pixel)
                {
                    const u32 ar = (i * albedo.height) / height;
                    const u32 ac = (j * albedo.width) / width;
                    const u8* albedoPixel = albedo.pixels.get() + usize(ar * albedo.width + ac) * albedo.channels;

                    const u32 opR = (i * opacity.height) / height;
                    const u32 opC = (j * opacity.width) / width;
                    const u8* opacityPixel = opacity.pixels.get() + usize(opR * opacity.width + opC) * opacity.channels;

                    pixel[0] = albedoPixel[0];
                    pixel[1] = albedoPixel[1];
                    pixel[2] = albedoPixel[2];
                    pixel[3] = opacityPixel[0];
                });

            dilate_alpha_mask_rgb(mip0, alphaCutoff);

            const f32 targetAlphaCoverage = compute_alpha_coverage(
                image_view_rgba<const u8>{out.get_data(0, 0, 0), width, height},
                alphaCutoff);

            for (u32 mipLevel = 1; mipLevel < numLevels; ++mipLevel)
            {
                const span<const byte> previous = out.get_data(mipLevel - 1, 0, 0);
                const span<byte> current = out.get_data(mipLevel, 0, 0);

                const u32 prevMipWidth = width >> (mipLevel - 1);
                const u32 prevMipHeight = height >> (mipLevel - 1);

                const u32 mipWidth = width >> mipLevel;
                const u32 mipHeight = height >> mipLevel;

                const image_view_rgba<u8> currentView{current, mipWidth, mipHeight};
                parallel_for_each_pixel(currentView,
                    alpha_weighted_box_filter_2x2{
                        linear_color_tag{},
                        image_view_rgba<const u8>{previous, prevMipWidth, prevMipHeight},
                    });
                preserve_alpha_coverage(currentView, targetAlphaCoverage, alphaCutoff);
            }

            return true;
        }
    }

    struct assimp::impl
    {
        // Create an Importer per file_importer, for thread-safety
        // Supposedly this is expensive, so we might want to evaluate different options in the future
        Assimp::Importer importer;

        // The scene, owned by the importer
        const aiScene* scene{};

        dynamic_array<import_artifact> artifacts;

        dynamic_array<assimp_import_mesh> importMeshes;
        dynamic_array<assimp_import_material> importMaterials;
        dynamic_array<assimp_import_sub_texture> importSubTextures;
        dynamic_array<assimp_import_merged_mr_texture> importMergedMrTextures;
        dynamic_array<assimp_import_merged_albedo_texture> importMergedAlbedoTextures;
        assimp_import_hierarchy importHierarchy;

        dynamic_array<string> sourceFiles;
        string_builder sourceFileDir;
        u32 embeddedWriteCounter{};
    };

    assimp::assimp() = default;

    assimp::~assimp() = default;

    bool assimp::init(const import_config& config, import_preview& preview)
    {
        m_impl = allocate_unique<impl>();

        constexpr u32 postProcessFlags =
            aiProcess_CalcTangentSpace | aiProcess_GenNormals | aiProcess_Triangulate | aiProcess_FlipUVs;
        const aiScene* const scene = m_impl->importer.ReadFile(config.sourceFile.c_str(), postProcessFlags);

        if (!scene || !scene->mRootNode)
        {
            return false;
        }

        m_impl->sourceFiles.push_back(config.sourceFile);
        filesystem::parent_path(m_impl->sourceFiles[0], m_impl->sourceFileDir);
        m_impl->scene = scene;

        string_builder nameBuilder;

        if (scene->HasMeshes())
        {
            m_impl->importMeshes.reserve(scene->mNumMeshes);

            for (u32 meshIndex = 0; meshIndex < scene->mNumMeshes; ++meshIndex)
            {
                auto* const aiMesh = scene->mMeshes[meshIndex];

                const u32 nodeIndex = preview.nodes.size32();

                m_impl->importMeshes.push_back({
                    .meshIndex = meshIndex,
                    .nodeIndex = nodeIndex,
                });

                nameBuilder.clear().append(aiMesh->mName.C_Str());

                if (nameBuilder.empty())
                {
                    nameBuilder.format("Mesh #{}", meshIndex);
                }

                preview.nodes.emplace_back(resource_type<mesh>, nameBuilder.as<string>());
            }
        }

        auto registerSubTexture = [this, scene, &config, &preview](const string& rawPath,
                                      bool swizzleMr,
                                      texture_usage usage = texture_usage::generic,
                                      f32 alphaCutoff = 0.5f) -> u32
        {
            if (rawPath.empty())
            {
                return InvalidTextureIndex;
            }

            string_builder keyBuilder;
            keyBuilder.append(rawPath);

            if (swizzleMr)
            {
                keyBuilder.append("#mr");
            }

            if (usage == texture_usage::normal_map)
            {
                keyBuilder.append("#normal");
            }
            else if (usage == texture_usage::alpha_mask)
            {
                keyBuilder.format("#alpha_mask:{}", alphaCutoff);
            }

            const string key = keyBuilder.as<string>();

            for (u32 i = 0; i < m_impl->importSubTextures.size32(); ++i)
            {
                if (m_impl->importSubTextures[i].key == key)
                {
                    return i;
                }
            }

            string sourceFile;
            bool isEmbedded = false;

            if (const aiTexture* embedded = scene->GetEmbeddedTexture(rawPath.c_str()))
            {
                if (embedded->mHeight != 0)
                {
                    log::warn("Uncompressed embedded texture {} is not supported for sub-import", rawPath);
                    return InvalidTextureIndex;
                }

                string_builder pathBuilder;
                pathBuilder.append(config.workDir)
                    .append_path_separator()
                    .format("EmbeddedTexture_{}", m_impl->embeddedWriteCounter++);

                if (embedded->achFormatHint[0] != '\0')
                {
                    pathBuilder.append(".").append(embedded->achFormatHint);
                }

                if (!filesystem::write_file(pathBuilder,
                        as_bytes(span{reinterpret_cast<const u8*>(embedded->pcData), usize(embedded->mWidth)}),
                        filesystem::write_mode::binary))
                {
                    log::error("Failed to write embedded texture to {}", pathBuilder);
                    return InvalidTextureIndex;
                }

                sourceFile = pathBuilder.as<string>();
                isEmbedded = true;
            }
            else
            {
                sourceFile = resolve_external_texture_path(m_impl->sourceFileDir, rawPath);
            }

            const u32 subTexIndex = m_impl->importSubTextures.size32();
            const usize subImportIndex = preview.children.size();

            auto& subImport = preview.children.emplace_back();
            subImport.sourceFile = sourceFile;
            subImport.skipSourceFiles = isEmbedded;

            if (swizzleMr)
            {
                auto& settings = subImport.settings;
                settings.init();

                const u32 swizzle = settings.child_array(settings.get_root(), "swizzle");
                settings.child_value(swizzle, {}, property_kind::u32, as_bytes(u32{2}));
                settings.child_value(swizzle, {}, property_kind::u32, as_bytes(u32{1}));
            }

            set_texture_usage(subImport.settings, usage, alphaCutoff);

            m_impl->importSubTextures.push_back({
                .key = key,
                .subImportIndex = subImportIndex,
            });

            return subTexIndex;
        };

        auto registerMergedMrTexture =
            [this, scene, &preview](const string& metalPath, const string& roughPath, string_view materialName) -> u32
        {
            for (u32 i = 0; i < m_impl->importMergedMrTextures.size32(); ++i)
            {
                const auto& existing = m_impl->importMergedMrTextures[i];

                if (existing.metalnessSource == metalPath && existing.roughnessSource == roughPath)
                {
                    return i;
                }
            }

            const u32 mergedIndex = m_impl->importMergedMrTextures.size32();
            const u32 nodeIndex = preview.nodes.size32();

            string_builder mrName;
            mrName.format("{}_MetalnessRoughness", materialName);

            preview.nodes.emplace_back(resource_type<texture>, mrName.as<string>());

            m_impl->importMergedMrTextures.push_back({
                .metalnessSource = metalPath,
                .roughnessSource = roughPath,
                .nodeIndex = nodeIndex,
            });

            auto trackExternalSource = [this, scene](const string& rawPath)
            {
                if (!rawPath.empty() && !scene->GetEmbeddedTexture(rawPath.c_str()))
                {
                    const string resolved = resolve_external_texture_path(m_impl->sourceFileDir, rawPath);

                    if (filesystem::exists(resolved).value_or(false))
                    {
                        m_impl->sourceFiles.push_back(resolved);
                    }
                }
            };

            trackExternalSource(metalPath);
            trackExternalSource(roughPath);

            return mergedIndex;
        };

        auto registerMergedAlbedoTexture = [this, scene, &preview](const string& albedoPath,
                                               const string& opacityPath,
                                               f32 alphaCutoff,
                                               string_view materialName) -> u32
        {
            for (u32 i = 0; i < m_impl->importMergedAlbedoTextures.size32(); ++i)
            {
                const auto& existing = m_impl->importMergedAlbedoTextures[i];

                if (existing.albedoSource == albedoPath && existing.opacitySource == opacityPath &&
                    existing.alphaCutoff == alphaCutoff)
                {
                    return i;
                }
            }

            const u32 mergedIndex = m_impl->importMergedAlbedoTextures.size32();
            const u32 nodeIndex = preview.nodes.size32();

            string_builder texName;
            texName.format("{}_AlbedoOpacity", materialName);

            preview.nodes.emplace_back(resource_type<texture>, texName.as<string>());

            m_impl->importMergedAlbedoTextures.push_back({
                .albedoSource = albedoPath,
                .opacitySource = opacityPath,
                .alphaCutoff = alphaCutoff,
                .nodeIndex = nodeIndex,
            });

            auto trackExternalSource = [this, scene](const string& rawPath)
            {
                if (!rawPath.empty() && !scene->GetEmbeddedTexture(rawPath.c_str()))
                {
                    const string resolved = resolve_external_texture_path(m_impl->sourceFileDir, rawPath);

                    if (filesystem::exists(resolved).value_or(false))
                    {
                        m_impl->sourceFiles.push_back(resolved);
                    }
                }
            };

            trackExternalSource(albedoPath);
            trackExternalSource(opacityPath);

            return mergedIndex;
        };

        if (scene->HasMaterials())
        {
            m_impl->importMaterials.reserve(scene->mNumMaterials);

            for (u32 materialIndex = 0; materialIndex < scene->mNumMaterials; ++materialIndex)
            {
                auto* const aiMaterial = scene->mMaterials[materialIndex];

                const u32 nodeIndex = preview.nodes.size32();

                nameBuilder.clear().append(aiMaterial->GetName().C_Str());

                if (nameBuilder.empty())
                {
                    nameBuilder.format("Material #{}", materialIndex);
                }

                const string materialName = nameBuilder.as<string>();
                preview.nodes.emplace_back(resource_type<material>, materialName);

                const string albedoPath =
                    get_material_texture_path(aiMaterial, aiTextureType_BASE_COLOR, aiTextureType_DIFFUSE);
                const string opacityPath = get_material_texture_path(aiMaterial, aiTextureType_OPACITY);
                const string normalPath =
                    get_material_texture_path(aiMaterial, aiTextureType_NORMAL_CAMERA, aiTextureType_NORMALS);
                const string emissivePath =
                    get_material_texture_path(aiMaterial, aiTextureType_EMISSION_COLOR, aiTextureType_EMISSIVE);

                string metalPath = get_material_texture_path(aiMaterial, aiTextureType_METALNESS);
                string roughPath = get_material_texture_path(aiMaterial, aiTextureType_DIFFUSE_ROUGHNESS);

                if (metalPath.empty() && roughPath.empty())
                {
                    const string combinedMrPath = get_material_texture_path(aiMaterial, aiTextureType_UNKNOWN);

                    if (!combinedMrPath.empty())
                    {
                        metalPath = combinedMrPath;
                        roughPath = combinedMrPath;
                    }
                }

                constexpr f32 defaultAlphaCutoff{0.5f};
                const bool hasSeparateOpacity = !opacityPath.empty() && !albedoPath.empty() && opacityPath != albedoPath;
                const bool isAlphaMask = !opacityPath.empty();

                assimp_import_material importMat{
                    .nodeIndex = nodeIndex,
                    .albedoSubTexture = hasSeparateOpacity
                        ? InvalidTextureIndex
                        : registerSubTexture(albedoPath,
                              false,
                              isAlphaMask ? texture_usage::alpha_mask : texture_usage::generic,
                              defaultAlphaCutoff),
                    .normalSubTexture = registerSubTexture(normalPath, false, texture_usage::normal_map),
                    .emissiveSubTexture = registerSubTexture(emissivePath, false),
                    .mergedAlbedoTexture = hasSeparateOpacity
                        ? registerMergedAlbedoTexture(albedoPath, opacityPath, defaultAlphaCutoff, materialName)
                        : InvalidTextureIndex,
                };

                if (!metalPath.empty() && metalPath == roughPath)
                {
                    importMat.mrSubTexture = registerSubTexture(metalPath, true);
                }
                else if (!metalPath.empty() || !roughPath.empty())
                {
                    importMat.mergedMrTexture = registerMergedMrTexture(metalPath, roughPath, materialName);
                }

                m_impl->importMaterials.push_back(importMat);
            }
        }

        {
            // Looks like there's only 1 hierarchy
            const u32 nodeIndex = preview.nodes.size32();

            m_impl->importHierarchy = {
                .nodeIndex = nodeIndex,
            };

            preview.nodes.emplace_back(resource_type<entity_hierarchy>, "Hierarchy");
        }

        return true;
    }

    bool assimp::import(import_context ctx)
    {
        entity_hierarchy_serialization_context ehCtx;

        if (!ehCtx.init())
        {
            log::error("Failed to initialize entity hierarchy context");
            return false;
        }

        const aiScene* const scene = m_impl->scene;

        const span importNodeConfigs = ctx.get_import_node_configs();
        const span importNodes = ctx.get_import_nodes();

        const auto& hierarchyNodeConfig = importNodeConfigs[m_impl->importHierarchy.nodeIndex];

        // Filled by the parallel for, if the string is empty we assume it failed
        const u32 numMeshes = scene->mNumMeshes;
        dynamic_array<string_builder> meshOutputs;
        meshOutputs.resize(numMeshes);

        // We could avoid creating jobs for meshes that are disabled, but currently there's no way in the UI to disable
        // import of a node
        parallel_for(
            [this, scene, &importNodeConfigs, &ctx, &meshOutputs](job_range r)
            {
                buffered_array<mesh_attribute, 8> attributes;

                for (u32 meshIndex = r.begin; meshIndex != r.end; ++meshIndex)
                {
                    const auto& importMesh = m_impl->importMeshes[meshIndex];
                    const auto& meshNodeConfig = importNodeConfigs[importMesh.nodeIndex];

                    if (!meshNodeConfig.enabled)
                    {
                        continue;
                    }

                    // We triangulate, so we expect triangles
                    constexpr u32 indicesPerFace = 3;

                    mesh srcMesh;

                    aiMesh* const aiMesh = scene->mMeshes[importMesh.meshIndex];

                    const auto indexFormat =
                        aiMesh->mNumVertices > std::numeric_limits<u16>::max() ? data_format::u32 : data_format::u16;

                    if (aiMesh->HasPositions())
                    {
                        attributes.push_back({
                            .kind = attribute_kind::position,
                            .format = data_format::vec3,
                        });
                    }

                    if (aiMesh->HasFaces())
                    {
                        attributes.push_back({
                            .kind = attribute_kind::indices,
                            .format = indexFormat,
                        });
                    }

                    if (aiMesh->HasNormals())
                    {
                        attributes.push_back({
                            .kind = attribute_kind::normal,
                            .format = data_format::vec3,
                        });
                    }

                    if (aiMesh->HasTangentsAndBitangents())
                    {
                        attributes.push_back({
                            .kind = attribute_kind::tangent,
                            .format = data_format::vec3,
                        });

                        attributes.push_back({
                            .kind = attribute_kind::bitangent,
                            .format = data_format::vec3,
                        });
                    }

                    if (aiMesh->HasTextureCoords(0))
                    {
                        attributes.push_back({
                            .kind = attribute_kind::uv0,
                            .format = data_format::vec2,
                        });
                    }

                    srcMesh.allocate(primitive_kind::triangle,
                        aiMesh->mNumVertices,
                        aiMesh->mNumFaces * indicesPerFace,
                        0,
                        attributes);

                    if (aiMesh->HasPositions())
                    {
                        const span positions = srcMesh.get_attribute<vec3>(attribute_kind::position);
                        std::memcpy(positions.data(), aiMesh->mVertices, positions.size_bytes());
                    }

                    if (aiMesh->HasNormals())
                    {
                        const span normals = srcMesh.get_attribute<vec3>(attribute_kind::normal);
                        std::memcpy(normals.data(), aiMesh->mNormals, normals.size_bytes());
                    }

                    if (aiMesh->HasTangentsAndBitangents())
                    {
                        const span tangents = srcMesh.get_attribute<vec3>(attribute_kind::tangent);
                        std::memcpy(tangents.data(), aiMesh->mTangents, tangents.size_bytes());

                        const span bitangents = srcMesh.get_attribute<vec3>(attribute_kind::bitangent);
                        std::memcpy(bitangents.data(), aiMesh->mBitangents, bitangents.size_bytes());
                    }

                    if (aiMesh->HasTextureCoords(0))
                    {
                        const span uv0 = srcMesh.get_attribute<vec2>(attribute_kind::uv0);
                        const aiVector3D* const srcUvs = aiMesh->mTextureCoords[0];

                        for (u32 v = 0; v < aiMesh->mNumVertices; ++v)
                        {
                            uv0[v] = {srcUvs[v].x, srcUvs[v].y};
                        }
                    }

                    if (aiMesh->HasFaces())
                    {
                        auto fillIndices = [aiMesh]<typename T>(span<T> indices)
                        {
                            auto outIt = indices.begin();

                            for (const auto& face : span{aiMesh->mFaces, aiMesh->mNumFaces})
                            {
                                if (face.mNumIndices != indicesPerFace)
                                {
                                    continue;
                                }

                                *outIt++ = narrow_cast<T>(face.mIndices[0]);
                                *outIt++ = narrow_cast<T>(face.mIndices[1]);
                                *outIt++ = narrow_cast<T>(face.mIndices[2]);
                            }
                        };

                        switch (indexFormat)
                        {
                        case data_format::u16:
                            fillIndices(srcMesh.get_attribute<u16>(attribute_kind::indices));
                            break;

                        case data_format::u32:
                            fillIndices(srcMesh.get_attribute<u32>(attribute_kind::indices));
                            break;

                        default:
                            unreachable();
                        }
                    }

                    mesh outMesh;

                    if (!mesh_processing::build_meshlets(srcMesh, outMesh))
                    {
                        log::error("Failed to build meshlets");
                        continue;
                    }

                    outMesh.update_aabb();

                    string_builder& outputPath = meshOutputs[meshIndex];

                    if (!save_mesh(outMesh, ctx.get_output_path(meshNodeConfig.id, outputPath, ".gltf")))
                    {
                        log::error("Failed to save mesh");

                        // Signals the import of the mesh failed
                        outputPath.clear();
                        continue;
                    }
                }
            },
            job_range{0, numMeshes},
            1);

        for (u32 meshIndex = 0; meshIndex < meshOutputs.size32(); ++meshIndex)
        {
            auto& outputPath = meshOutputs[meshIndex];

            const auto& importMesh = m_impl->importMeshes[meshIndex];
            const auto& meshNodeConfig = importNodeConfigs[importMesh.nodeIndex];

            m_impl->artifacts.push_back({
                .id = meshNodeConfig.id,
                .type = resource_type<mesh>,
                .name = importNodes[importMesh.nodeIndex].name,
                .path = outputPath.as<string>(),
            });
        }

        for (auto& subTex : m_impl->importSubTextures)
        {
            const span childNodes = ctx.get_child_import_nodes(subTex.subImportIndex);
            const span childNodeConfigs = ctx.get_child_import_node_configs(subTex.subImportIndex);

            if (childNodes.size() == 1 && childNodeConfigs[0].enabled &&
                childNodes[0].artifactType == resource_type<texture>)
            {
                subTex.id = childNodeConfigs[0].id;
            }
        }

        for (auto& mergedMr : m_impl->importMergedMrTextures)
        {
            const auto& nodeConfig = importNodeConfigs[mergedMr.nodeIndex];

            if (!nodeConfig.enabled)
            {
                continue;
            }

            loaded_image_r8 metalImg{};
            loaded_image_r8 roughImg{};

            const bool hasMetal =
                load_grayscale_source(scene, m_impl->sourceFileDir, mergedMr.metalnessSource, metalImg);
            const bool hasRough =
                load_grayscale_source(scene, m_impl->sourceFileDir, mergedMr.roughnessSource, roughImg);

            if (!hasMetal && !hasRough)
            {
                log::error("Failed to load metalness/roughness textures for {}", importNodes[mergedMr.nodeIndex].name);
                continue;
            }

            texture outTex;

            if (!build_merged_mr_texture(outTex, hasMetal ? &metalImg : nullptr, hasRough ? &roughImg : nullptr))
            {
                log::error("Failed to build merged metalness/roughness texture for {}",
                    importNodes[mergedMr.nodeIndex].name);
                continue;
            }

            string_builder outputPath;

            if (!outTex.save(ctx.get_output_path(nodeConfig.id, outputPath, ".ktx")))
            {
                log::error("Failed to save merged metalness/roughness texture to {}", outputPath);
                continue;
            }

            mergedMr.id = nodeConfig.id;

            m_impl->artifacts.push_back({
                .id = nodeConfig.id,
                .type = resource_type<texture>,
                .name = importNodes[mergedMr.nodeIndex].name,
                .path = outputPath.as<string>(),
            });
        }

        for (auto& mergedAlbedo : m_impl->importMergedAlbedoTextures)
        {
            const auto& nodeConfig = importNodeConfigs[mergedAlbedo.nodeIndex];

            if (!nodeConfig.enabled)
            {
                continue;
            }

            loaded_image_r8 albedoImg{};
            loaded_image_r8 opacityImg{};

            const bool hasAlbedo = load_rgba_source(scene, m_impl->sourceFileDir, mergedAlbedo.albedoSource, albedoImg);
            const bool hasOpacity =
                load_grayscale_source(scene, m_impl->sourceFileDir, mergedAlbedo.opacitySource, opacityImg);

            if (!hasAlbedo || !hasOpacity)
            {
                log::error("Failed to load albedo/opacity textures for {}",
                    importNodes[mergedAlbedo.nodeIndex].name);
                continue;
            }

            texture outTex;

            if (!build_merged_albedo_opacity_texture(outTex, albedoImg, opacityImg, mergedAlbedo.alphaCutoff))
            {
                log::error("Failed to build merged albedo/opacity texture for {}",
                    importNodes[mergedAlbedo.nodeIndex].name);
                continue;
            }

            if (!process_texture(outTex,
                    {
                        .usage = texture_usage::alpha_mask,
                        .alphaCutoff = mergedAlbedo.alphaCutoff,
                        .target = ctx.get_target(),
                    }))
            {
                log::error("Failed to process merged albedo/opacity texture for {}",
                    importNodes[mergedAlbedo.nodeIndex].name);
                continue;
            }

            string_builder outputPath;

            if (!outTex.save(ctx.get_output_path(nodeConfig.id, outputPath, ".ktx")))
            {
                log::error("Failed to save merged albedo/opacity texture to {}", outputPath);
                continue;
            }

            mergedAlbedo.id = nodeConfig.id;

            m_impl->artifacts.push_back({
                .id = nodeConfig.id,
                .type = resource_type<texture>,
                .name = importNodes[mergedAlbedo.nodeIndex].name,
                .path = outputPath.as<string>(),
            });
        }

        auto getSubTextureRef = [this](u32 subTexIndex) -> resource_ref<texture>
        {
            if (subTexIndex != InvalidTextureIndex && !m_impl->importSubTextures[subTexIndex].id.is_nil())
            {
                return resource_ref<texture>{m_impl->importSubTextures[subTexIndex].id};
            }

            return {};
        };

        for (u32 materialIndex = 0; materialIndex < scene->mNumMaterials; ++materialIndex)
        {
            const auto& importMaterial = m_impl->importMaterials[materialIndex];
            const auto& materialNodeConfig = importNodeConfigs[importMaterial.nodeIndex];

            if (!materialNodeConfig.enabled)
            {
                continue;
            }

            material outMaterial;

            const aiMaterial* aiMaterial = scene->mMaterials[materialIndex];

            vec3 albedo = vec3::splat(1.f);
            vec3 emissiveFactor = vec3::splat(0.f);
            f32 emissiveMultiplier = 1.f;
            f32 metallic = 0.f;
            f32 roughness = .5f;
            f32 ior = 1.5f;

            resource_ref<texture> albedoTexture = getSubTextureRef(importMaterial.albedoSubTexture);
            resource_ref<texture> metalnessRoughnessTexture = getSubTextureRef(importMaterial.mrSubTexture);
            resource_ref<texture> normalMapTexture = getSubTextureRef(importMaterial.normalSubTexture);
            resource_ref<texture> emissiveTexture = getSubTextureRef(importMaterial.emissiveSubTexture);

            if (!albedoTexture && importMaterial.mergedAlbedoTexture != InvalidTextureIndex)
            {
                const auto& mergedAlbedo = m_impl->importMergedAlbedoTextures[importMaterial.mergedAlbedoTexture];

                if (!mergedAlbedo.id.is_nil())
                {
                    albedoTexture = resource_ref<texture>{mergedAlbedo.id};
                }
            }

            if (!metalnessRoughnessTexture && importMaterial.mergedMrTexture != InvalidTextureIndex)
            {
                const auto& mergedMr = m_impl->importMergedMrTextures[importMaterial.mergedMrTexture];

                if (!mergedMr.id.is_nil())
                {
                    metalnessRoughnessTexture = resource_ref<texture>{mergedMr.id};
                }
            }

            if (aiColor4D color; aiGetMaterialColor(aiMaterial, AI_MATKEY_BASE_COLOR, &color) == AI_SUCCESS)
            {
                albedo = {color.r, color.g, color.b};
            }

            if (aiColor4D color; aiGetMaterialColor(aiMaterial, AI_MATKEY_COLOR_EMISSIVE, &color) == AI_SUCCESS)
            {
                emissiveFactor = {color.r, color.g, color.b};
            }

            if (emissiveTexture && emissiveFactor.x == 0.f && emissiveFactor.y == 0.f && emissiveFactor.z == 0.f)
            {
                emissiveFactor = vec3::splat(1.f);
            }

            if (f32 factor; aiGetMaterialFloat(aiMaterial, AI_MATKEY_METALLIC_FACTOR, &factor) == AI_SUCCESS)
            {
                metallic = factor;
            }

            if (f32 factor; aiGetMaterialFloat(aiMaterial, AI_MATKEY_ROUGHNESS_FACTOR, &factor) == AI_SUCCESS)
            {
                roughness = factor;
            }

            if (f32 factor; aiGetMaterialFloat(aiMaterial, AI_MATKEY_EMISSIVE_INTENSITY, &factor) == AI_SUCCESS)
            {
                emissiveMultiplier = factor;
            }

            if (f32 factor; aiGetMaterialFloat(aiMaterial, AI_MATKEY_REFRACTI, &factor) == AI_SUCCESS)
            {
                ior = factor;
            }

            {
                const string opacityPath = get_material_texture_path(aiMaterial, aiTextureType_OPACITY);

                if (!opacityPath.empty())
                {
                    loaded_image_r8 opacityImg{};

                    if (load_grayscale_source(scene, m_impl->sourceFileDir, opacityPath, opacityImg) &&
                        image_processing::is_cutout_opacity_map(opacityImg.pixels.get(),
                            opacityImg.width,
                            opacityImg.height,
                            opacityImg.channels))
                    {
                        outMaterial.set_property(pbr::AlphaCutoff, 0.5f);
                    }
                }
                else if (importMaterial.albedoSubTexture != InvalidTextureIndex)
                {
                    auto& subTex = m_impl->importSubTextures[importMaterial.albedoSubTexture];

                    if (!subTex.checkedCutout && !subTex.id.is_nil())
                    {
                        subTex.checkedCutout = true;

                        string_builder texPath;
                        const cstring_view ktxPath = ctx.get_output_path(subTex.id, texPath, ".ktx");

                        texture loadedTex;

                        if (loadedTex.load(ktxPath))
                        {
                            subTex.isCutout = is_cutout_texture(loadedTex);
                        }
                    }

                    if (subTex.isCutout)
                    {
                        outMaterial.set_property(pbr::AlphaCutoff, 0.5f);
                    }
                }
            }

            // TODO: If the material has specular, we need to convert to metallic

            outMaterial.set_property<material_type_tag::linear_color>(pbr::Albedo, albedo);

            outMaterial.set_property<material_type_tag::linear_color>(pbr::Emissive, emissiveFactor);
            outMaterial.set_property(pbr::EmissiveMultiplier, emissiveMultiplier);

            outMaterial.set_property(pbr::Metalness, metallic);
            outMaterial.set_property(pbr::Roughness, roughness);
            outMaterial.set_property(pbr::IndexOfRefraction, ior);

            outMaterial.set_property(pbr::AlbedoTexture, albedoTexture);
            outMaterial.set_property(pbr::MetalnessRoughnessTexture, metalnessRoughnessTexture);
            outMaterial.set_property(pbr::NormalMapTexture, normalMapTexture);
            outMaterial.set_property(pbr::EmissiveTexture, emissiveTexture);

            string_builder outputPath;
            ctx.get_output_path(materialNodeConfig.id, outputPath, ".omaterial");

            if (!outMaterial.save(outputPath))
            {
                log::error("Failed to save material to {}", outputPath);
                continue;
            }

            m_impl->artifacts.push_back({
                .id = materialNodeConfig.id,
                .type = resource_type<material>,
                .name = importNodes[importMaterial.nodeIndex].name,
                .path = outputPath.as<string>(),
            });
        }

        for (u32 hierarchyIndex = 0; hierarchyIndex < 1; ++hierarchyIndex)
        {
            if (!hierarchyNodeConfig.enabled)
            {
                continue;
            }

            entity_hierarchy h;

            if (!h.init(ehCtx.get_type_registry()))
            {
                log::error("Failed to initialize entity hierarchy");
                continue;
            }

            auto& reg = h.get_entity_registry();

            struct stack_info
            {
                ecs::entity parent;
                aiNode* node;
            };

            deque<stack_info> stack;

            stack.push_back({
                .parent = {},
                .node = scene->mRootNode,
            });

            while (!stack.empty())
            {
                const auto [parent, node] = stack.back();
                stack.pop_back();

                aiVector3D aiScale, aiPosition;
                aiQuaternion aiRotation;
                node->mTransformation.Decompose(aiScale, aiRotation, aiPosition);

                const vec3 scale = {.x = aiScale.x, .y = aiScale.y, .z = aiScale.z};
                const quaternion rotation{.x = aiRotation.x, .y = aiRotation.y, .z = aiRotation.z, .w = aiRotation.w};
                const vec3 translation = {.x = aiPosition.x, .y = aiPosition.y, .z = aiPosition.z};

                const auto e = ecs_utility::create_named_physical_entity(reg,
                    node->mName.C_Str(),
                    parent,
                    translation,
                    rotation,
                    scale);

                if (node->mNumMeshes >= 0)
                {
                    for (u32 meshIndex : span{node->mMeshes, node->mNumMeshes})
                    {
                        const auto& importMesh = m_impl->importMeshes[meshIndex];
                        const auto& meshNode = importNodes[importMesh.nodeIndex];

                        const auto m = ecs_utility::create_named_physical_entity<mesh_component>(reg,
                            meshNode.name,
                            e,
                            vec3::splat(0.f),
                            quaternion::identity(),
                            vec3::splat(1.f));

                        const u32 materialIndex = scene->mMeshes[meshIndex]->mMaterialIndex;

                        const auto& meshNodeConfig = importNodeConfigs[importMesh.nodeIndex];

                        auto& sm = reg.get<mesh_component>(m);
                        sm.mesh = resource_ref<mesh>{meshNodeConfig.id};
                        sm.material = resource_ref<material>{materialIndex < scene->mNumMaterials
                                ? importNodeConfigs[m_impl->importMaterials[materialIndex].nodeIndex].id
                                : uuid{}};
                    }
                }

                for (aiNode* child : span{node->mChildren, node->mNumChildren})
                {
                    stack.push_back({.parent = e, .node = child});
                }
            }

            string_builder outputPath;
            ctx.get_output_path(hierarchyNodeConfig.id, outputPath, ".ohierarchy");

            if (!h.save(outputPath, ehCtx))
            {
                log::error("Failed to save entity hierarchy");
                continue;
            }

            m_impl->artifacts.push_back({
                .id = hierarchyNodeConfig.id,
                .type = resource_type<oblo::entity_hierarchy>,
                .name = importNodes[m_impl->importHierarchy.nodeIndex].name,
                .path = outputPath.as<string>(),
            });
        }

        return true;
    }

    file_import_results assimp::get_results()
    {
        return {
            .artifacts = m_impl->artifacts,
            .sourceFiles = m_impl->sourceFiles,
        };
    }
}