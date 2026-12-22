module quad;

uint quad_bitfield_extract(uint src, uint off, uint bits)
{
    const uint mask = (1u << bits) - 1u;
    return (src >> off) & mask;
}

uint quad_bitfield_insert(uint src, uint ins, uint bits)
{
    const uint mask = (1u << bits) - 1u;
    return (ins & mask) | (src & (~mask));
}

/// Remaps a linear int in [0, 63] to an 8x8 grid in morton order
public uint2 quad_remap_lane_8x8(uint lane)
{
    return uint2(
        quad_bitfield_insert(quad_bitfield_extract(lane, 2u, 3u), lane, 1u),
        quad_bitfield_insert(quad_bitfield_extract(lane, 3u, 3u), quad_bitfield_extract(lane, 1u, 2u), 2u));
}
