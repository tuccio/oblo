#ifndef OBLO_RENDERER_NRD_GLSL
#define OBLO_RENDERER_NRD_GLSL

#define NRD_GLSL
#include <NRD.hlsli>

// NRD uses 2 bits to avoid blurring across different material IDs
const uint NRD_MATERIAL_ID_PBR_OPAQUE = 0;

#endif
