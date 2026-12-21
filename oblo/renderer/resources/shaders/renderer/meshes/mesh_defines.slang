module mesh_defines;

// Must match oblo::vertex_attributes in C++
public enum vertex_attribute : uint
{
    position = 0u,
    normal = 1u,
    tangent = 2u,
    bitangent = 3u,
    uv0 = 4u,
    joint_indices = 5u,
    joint_weights = 6u,
    count = 7u,
};

public enum mesh_data_slot : uint
{
    draw_range = 0u,
    aabbs = 1u,
    full_index_buffer = 2u,
    count = 3u,
};

public enum mesh_index_type : uint
{
    none = 0u,
    u8 = 1u,
    u16 = 2u,
    u32 = 3u,
};

public static const uint OBLO_MESHLET_MAX_VERTICES = 64u;
public static const uint OBLO_MESHLET_MAX_PRIMITIVES = 124u;
