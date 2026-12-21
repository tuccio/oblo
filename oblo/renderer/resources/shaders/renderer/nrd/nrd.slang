#pragma once

// Slang compiles HLSL directly — no #define NRD_GLSL or [flatten] CMake patch required!
#include <NRD.hlsli>

// NRD uses 2 bits to avoid blurring across different material IDs
public static const uint NRD_MATERIAL_ID_PBR_OPAQUE = 0u;
