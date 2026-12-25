#version 460

#extension GL_EXT_mesh_shader : enable
#ifdef OBLO_ALPHA_MASK
#extension GL_EXT_nonuniform_qualifier : enable

layout(set = 1, binding = 34) uniform sampler g_UserSampler;
layout(set = 2, binding = 33) uniform texture2D g_Textures2D[];
#endif

#ifdef OBLO_ALPHA_MASK
layout(location = 0) in vec2 in_UV0;
layout(location = 1) perprimitiveEXT flat in uvec2 in_VisibilityBufferData;
layout(location = 2) perprimitiveEXT flat in uint in_AlbedoTexture;
layout(location = 3) perprimitiveEXT flat in float in_AlphaCutoff;
#else
layout(location = 0) perprimitiveEXT flat in uvec2 in_VisibilityBufferData;
#endif

layout(location = 0) out uvec2 out_VisibilityBuffer;

void main()
{
#ifdef OBLO_ALPHA_MASK
    if (in_AlphaCutoff > 0.0 && in_AlbedoTexture != 0u)
    {
        const uint textureIndex = in_AlbedoTexture & (~0u >> 4u);
        const float alpha = texture(sampler2D(g_Textures2D[nonuniformEXT(textureIndex)], g_UserSampler), in_UV0).a;

        if (alpha < in_AlphaCutoff)
        {
            discard;
        }
    }
#endif

    out_VisibilityBuffer = in_VisibilityBufferData;
}