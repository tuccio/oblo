import renderer.instances;
import renderer.material;
import visibility.visibility_buffer;

[[vk::binding(0, 0), vk::image_format("rg32ui")]]
RWTexture2D<uint2> t_InVisibilityBuffer;

[[vk::binding(1, 0)]]
RWStructuredBuffer<uint> b_IndirectArgs; // 5 x DispatchIndirectCommand (3 uints each)
[[vk::binding(2, 0)]]
RWStructuredBuffer<uint> b_StandardTiles;
[[vk::binding(3, 0)]]
RWStructuredBuffer<uint> b_LayeredTiles;
[[vk::binding(4, 0)]]
RWStructuredBuffer<uint> b_SSSTiles;
[[vk::binding(5, 0)]]
RWStructuredBuffer<uint> b_GlassTiles;
[[vk::binding(6, 0)]]
RWStructuredBuffer<uint> b_CoatTiles;

static const uint kMatBitLayered = 1u << 0u;
static const uint kMatBitSSS = 1u << 1u;
static const uint kMatBitGlass = 1u << 2u;
static const uint kMatBitCoat = 1u << 3u;

// Indirect dispatch slot indices (each command is 3 uints: x, y, z).
static const uint kSlotStandard = 0u;
static const uint kSlotLayered = 3u;
static const uint kSlotSSS = 6u;
static const uint kSlotGlass = 9u;
static const uint kSlotCoat = 12u;

groupshared uint s_TileMask;

[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 groupId: SV_GroupID, uint3 groupThreadId: SV_GroupThreadID, uint groupIndex: SV_GroupIndex)
{
    if (groupIndex == 0u)
    {
        s_TileMask = 0u;
    }

    GroupMemoryBarrierWithGroupSync();

    uint2 resolution;
    t_InVisibilityBuffer.GetDimensions(resolution.x, resolution.y);

    const uint2 screenPos = groupId.xy * 8u + groupThreadId.xy;
    if (screenPos.x < resolution.x && screenPos.y < resolution.y)
    {
        visibility_buffer_data vb;
        if (visibility_buffer_parse(t_InVisibilityBuffer[screenPos], vb))
        {
            gpu_material* mat = get_instance_data_ptr(vb.instanceTableId, Materials, vb.instanceId);
            uint bits = 0u;

            if (mat->coatWeight > 0.0f || mat->fuzzWeight > 0.0f || mat->thinFilmWeight > 0.0f ||
                mat->subsurfaceWeight > 0.0f || mat->transmissionWeight > 0.0f)
            {
                bits |= kMatBitLayered;
            }

            if (mat->subsurfaceWeight > 0.0f)
            {
                bits |= kMatBitSSS;
            }

            if (mat->transmissionWeight > 0.0f)
            {
                bits |= kMatBitGlass;
            }

            if (mat->coatWeight > 0.0f)
            {
                bits |= kMatBitCoat;
            }

            if (bits != 0u)
            {
                InterlockedOr(s_TileMask, bits);
            }
        }
    }

    GroupMemoryBarrierWithGroupSync();

    if (groupIndex == 0u)
    {
        const uint packedTile = (groupId.x & 0xffffu) | ((groupId.y & 0xffffu) << 16u);
        const uint mask = s_TileMask;

        if ((mask & kMatBitLayered) == 0u)
        {
            uint idx;
            InterlockedAdd(b_IndirectArgs[kSlotStandard], 1u, idx);
            b_StandardTiles[idx] = packedTile;
        }
        else
        {
            uint idx;
            InterlockedAdd(b_IndirectArgs[kSlotLayered], 1u, idx);
            b_LayeredTiles[idx] = packedTile;
        }

        if ((mask & kMatBitSSS) != 0u)
        {
            uint idx;
            InterlockedAdd(b_IndirectArgs[kSlotSSS], 1u, idx);
            b_SSSTiles[idx] = packedTile;
        }

        if ((mask & kMatBitGlass) != 0u)
        {
            uint idx;
            InterlockedAdd(b_IndirectArgs[kSlotGlass], 1u, idx);
            b_GlassTiles[idx] = packedTile;
        }

        if ((mask & kMatBitCoat) != 0u)
        {
            uint idx;
            InterlockedAdd(b_IndirectArgs[kSlotCoat], 1u, idx);
            b_CoatTiles[idx] = packedTile;
        }
    }
}
