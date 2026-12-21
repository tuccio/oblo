module debug_printf;

// Link-time constant provided by the in-memory oblo_config module in slang_compiler.
// Slang dead-code eliminates printf() calls from SPIR-V when false.
//
//     if (OBLO_DEBUG_PRINTF_ENABLED)
//         printf("pos = [ %f, %f, %f ]\n", p.x, p.y, p.z);
public extern static const bool OBLO_DEBUG_PRINTF_ENABLED;

public bool debug_is_center(uint2 position, uint2 resolution)
{
    return all(position == (resolution / 2u));
}
