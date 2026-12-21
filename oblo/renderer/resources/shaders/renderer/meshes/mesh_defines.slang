module mesh_defines;

// Must match oblo::vertex_attributes in C++
public static const uint OBLO_VERTEX_ATTRIBUTE_POSITION = 0u;
public static const uint OBLO_VERTEX_ATTRIBUTE_NORMAL = 1u;
public static const uint OBLO_VERTEX_ATTRIBUTE_TANGENT = 2u;
public static const uint OBLO_VERTEX_ATTRIBUTE_BITANGENT = 3u;
public static const uint OBLO_VERTEX_ATTRIBUTE_UV0 = 4u;
public static const uint OBLO_VERTEX_ATTRIBUTE_JOINT_INDICES = 5u;
public static const uint OBLO_VERTEX_ATTRIBUTE_JOINT_WEIGHTS = 6u;
public static const uint OBLO_VERTEX_ATTRIBUTE_MAX = 7u;

public static const uint OBLO_MESH_DATA_DRAW_RANGE = 0u;
public static const uint OBLO_MESH_DATA_AABBS = 1u;
public static const uint OBLO_MESH_DATA_FULL_INDEX_BUFFER = 2u;
public static const uint OBLO_MESH_DATA_MAX = 3u;

public static const uint OBLO_MESH_DATA_INDEX_TYPE_NONE = 0u;
public static const uint OBLO_MESH_DATA_INDEX_TYPE_U8 = 1u;
public static const uint OBLO_MESH_DATA_INDEX_TYPE_U16 = 2u;
public static const uint OBLO_MESH_DATA_INDEX_TYPE_U32 = 3u;

public static const uint OBLO_MESHLET_MAX_VERTICES = 64u;
public static const uint OBLO_MESHLET_MAX_PRIMITIVES = 124u;
