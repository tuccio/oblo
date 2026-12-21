module debug_printf;

import oblo_gen;

// Generated constant provided by the in-memory oblo_gen module in pass_manager.
// Slang dead-code eliminates printf() calls from SPIR-V when false.
//
//     if (OBLO_DEBUG_PRINTF_ENABLED)
//         printf("pos = [ %f, %f, %f ]\n", p.x, p.y, p.z);
public static const bool OBLO_DEBUG_PRINTF_ENABLED = oblo.gen.debug_printf_enabled;

public bool debug_is_center(uint2 position, uint2 resolution)
{
    return all(position == (resolution / 2u));
}
