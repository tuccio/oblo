#pragma once

#include <oblo/math/vec3.hpp>
#include <oblo/reflection/codegen/annotations.hpp>

namespace oblo
{
    enum class fog_volume_shape : u8
    {
        box,
        sphere,
    } OBLO_ENUM();

    /// @brief Local participating media volume bounded by the entity's transform.
    struct fog_volume_component
    {
        /// Scattering albedo of the medium inside the volume.
        OBLO_PROPERTY(LinearColor)
        vec3 albedo;

        /// Extinction inside the volume, in 1/m.
        f32 density;

        /// Additional absorption, as a fraction of the scattering coefficient.
        f32 absorption;

        /// Soft edge falloff in [0, 1]. 0 = hard boundary, 1 = fades smoothly from center to edge.
        f32 edgeFalloff;

        /// Shape of the local volume (bounds come from the entity's transform).
        fog_volume_shape shape;
    } OBLO_COMPONENT("d4f28a17-9b63-4e2c-8f51-3c7e9a2b6d10", ScriptAPI);
}
