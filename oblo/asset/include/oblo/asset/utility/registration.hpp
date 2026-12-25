#pragma once

#include <oblo/asset/providers/native_asset_provider.hpp>
#include <oblo/core/span.hpp>

namespace oblo
{
    class asset_registry;
    class file_importers_provider;
    class resource_types_provider;

    void register_file_importers(asset_registry& registry, span<const file_importers_provider* const> providers);

    void register_native_asset_types(asset_registry& registry, span<const native_asset_provider* const> providers);

    void register_artifact_override_appliers(
        asset_registry& registry, span<const resource_types_provider* const> providers);
}