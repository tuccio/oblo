#pragma once

#include <oblo/reflection/codegen/annotations.hpp>
#include <oblo/math/vec3.hpp>
#include <oblo/math/vec3u.hpp>

namespace oblo
{
    /// @brief Global participating media, using an exponential height fog density distribution.
    struct fog_component
    {
        /// Scattering albedo of the medium.
        OBLO_PROPERTY(LinearColor)
        vec3 albedo;

        /// Extinction at the base height, in 1/m.
        f32 density;

        /// Additional absorption, as a fraction of the scattering coefficient.
        f32 absorption;

        /// How quickly density decays with height above the entity's world Y position. 0 means uniform fog.
        f32 heightFalloff;

        /// Henyey-Greenstein asymmetry parameter in the range [0, 1).
        f32 anisotropy;

        /// Maximum distance covered by the fog.
        f32 maxDistance;

        /// Froxel grid resolution (width, height, depth).
        vec3u grid;
    } OBLO_COMPONENT("5c0b7f0e-3a8c-4f4e-9a52-6b8d2f1e7c34", ScriptAPI);
}
