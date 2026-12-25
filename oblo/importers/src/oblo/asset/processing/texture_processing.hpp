#pragma once

#include <oblo/asset/import/artifact_target.hpp>
#include <oblo/core/types.hpp>

namespace oblo
{
    class data_document;
    class texture;
}

namespace oblo::importers
{
    enum class texture_usage : u8
    {
        generic,
        normal_map,
        alpha_mask,
    };

    struct texture_processing_options
    {
        texture_usage usage = texture_usage::generic;
        f32 alphaCutoff = 0.5f;
        artifact_target target{};
    };

    texture_usage parse_texture_usage(const data_document& settings);
    texture_processing_options parse_texture_processing_options(const data_document& settings, artifact_target target);
    void set_texture_usage(data_document& settings, texture_usage usage, f32 alphaCutoff = 0.5f);
    bool process_texture(texture& tex, const texture_processing_options& options);
    bool is_cutout_texture(const texture& tex);
}
