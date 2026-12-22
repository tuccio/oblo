module surfel_data;

import ecs.entity;
import renderer.constants;
import renderer.utility.hash_map;

public static const uint SURFEL_GRID_BINDING = 50u;
public static const uint SURFEL_GRID_HASH_BINDING = 60u;
public static const uint SURFEL_GRID_DATA_BINDING = 51u;
public static const uint SURFEL_STACK_BINDING = 52u;
public static const uint SURFEL_SPAWN_DATA_BINDING = 53u;
public static const uint SURFEL_DATA_BINDING = 54u;
public static const uint SURFEL_LIGHTING_DATA_IN_BINDING = 55u;
public static const uint SURFEL_LIGHTING_DATA_OUT_BINDING = 56u;
public static const uint SURFEL_LIGHT_ESTIMATOR_DATA_BINDING = 57u;
public static const uint SURFEL_METRICS_BINDING = 58u;
public static const uint SURFEL_LAST_USAGE_BINDING = 59u;

public static const float NO_SURFELS_NEEDED = 1e6f;
public static const uint SURFEL_MAX_RAYS_PER_SURFEL = 128u;
public static const float SURFEL_SHARING_SCALE = 4.0f;
public static const float SURFEL_SHARING_SCALE2 = SURFEL_SHARING_SCALE * SURFEL_SHARING_SCALE;
public static const float SURFEL_SHARING_SPAWN_SCALE = SURFEL_SHARING_SCALE * 0.85f;
public static const float SURFEL_RADIUS_SCALE = 0.02f;
public static const uint SURFEL_HASH_MAX_PROBES = 4u;
public static const uint SURFEL_INACTIVE_KILL_THRESHOLD_MAX = 200u;
public static const uint SURFEL_INACTIVE_KILL_THRESHOLD_MIN = 10u;
public static const uint SURFEL_SECONDARY_USAGE_PRIORITY_PENALTY = 150u;

public struct surfel_spawn_data
{
    public ecs_entity entity;
    public uint packedMeshletAndTriangleId;
    public float barycentricU;
    public float barycentricV;
    public uint spawnTimestamp;
};

public struct surfel_data
{
    public float3 positionWS;
    public float radius;
    public float3 normalWS;
    public uint requestedRays;
};

public struct surfel_grid_header
{
    public float3 boundsMin;
    public float cellSize;
    public float3 boundsMax;
    public uint maxSurfels;
    public int3 cellsCount;
    public uint currentTimestamp;
};

public struct surfel_grid_cell
{
    public uint surfelsCount;
    public uint surfelsBegin;
};

public struct surfel_tile_data
{
    public float worstPixelCoverage;
    public surfel_spawn_data spawnData;
};

public struct surfel_lighting_data
{
    public float3 irradiance;
    public uint numSamples;
};

public struct surfel_light_estimator_data
{
    public float3 shortTermMean;
    public float varianceBasedBlendReduction;
    public float3 variance;
    public float inconsistency;
};

public struct surfel_metrics
{
    public uint primaryRayCasts;
    public uint shadowRayCasts;
    public uint surfelsAlive;
    public uint surfelsSpawned;
    public uint surfelsKilled;
    public uint surfelsExcessAllocations;
    public uint surfelsMultiplicityFailures;
    public uint hashAcquireSuccess;
    public uint hashCollisions;
    public uint hashFailures;
};

public struct surfel_grid_cell_iterator
{
    public uint index;
    public uint begin;
    public uint end;
};

public surfel_grid_cell_iterator surfel_grid_cell_iterator_begin(surfel_grid_cell cell)
{
    surfel_grid_cell_iterator it;
    it.index = cell.surfelsBegin;
    it.begin = cell.surfelsBegin;
    it.end = cell.surfelsBegin + cell.surfelsCount;
    return it;
}

public bool surfel_grid_cell_iterator_has_next(surfel_grid_cell_iterator it)
{
    return it.index != it.end;
}

public void surfel_grid_cell_iterator_advance(inout surfel_grid_cell_iterator it)
{
    ++it.index;
}

public uint surfel_grid_cell_hash(surfel_grid_header h, int3 cell)
{
    const uint id = uint(cell.x + cell.y * h.cellsCount.x + cell.z * h.cellsCount.x * h.cellsCount.y);
    return hash_map_calculate(id);
}

public int3 surfel_grid_find_cell(surfel_grid_header h, float3 positionWS)
{
    return int3((positionWS - h.boundsMin) / h.cellSize);
}

public bool surfel_grid_has_cell(surfel_grid_header h, int3 cell)
{
    return all(cell >= int3(0)) && all(cell < h.cellsCount);
}

public bool surfel_spawn_data_is_alive(surfel_spawn_data spawnData)
{
    return ecs_entity_is_valid(spawnData.entity);
}

public surfel_spawn_data surfel_spawn_data_invalid()
{
    surfel_spawn_data d;
    d.entity = ecs_entity_invalid();
    d.packedMeshletAndTriangleId = 0xffffffffu;
    d.barycentricU = -1.0f;
    d.barycentricV = -1.0f;
    d.spawnTimestamp = 0u;
    return d;
}

public surfel_data surfel_data_invalid()
{
    surfel_data d;
    d.positionWS = float3(float_positive_infinity());
    d.normalWS = float3(float_positive_infinity());
    d.radius = 0.0f;
    d.requestedRays = 0u;
    return d;
}

public bool surfel_data_is_alive(surfel_data d)
{
    return !isinf(d.positionWS.x);
}

public float surfel_clamp_radius(surfel_grid_header h, float radius)
{
    const float minRadius = 0.05f * h.cellSize;
    const float maxRadius = 0.5f * h.cellSize / SURFEL_SHARING_SCALE;
    return clamp(radius, minRadius, maxRadius);
}

public float surfel_estimate_radius(surfel_grid_header h, float3 cameraPosition, float3 surfelPosition)
{
    const float3 v = surfelPosition - cameraPosition;
    return surfel_clamp_radius(h, SURFEL_RADIUS_SCALE * sqrt(dot(v, v)));
}

public surfel_lighting_data surfel_lighting_data_new()
{
    surfel_lighting_data r;
    r.irradiance = float3(0.0f);
    r.numSamples = 0u;
    return r;
}

public surfel_light_estimator_data surfel_light_estimator_data_new()
{
    surfel_light_estimator_data r;
    r.shortTermMean = float3(0.0f);
    r.varianceBasedBlendReduction = 0.0f;
    r.variance = float3(0.0f);
    r.inconsistency = 0.0f;
    return r;
}

// Byte offsets matching std430 header+array buffer layouts
public static const uint SURFEL_GRID_HEADER_SIZE = 48u;
public static const uint SURFEL_GRID_CELL_SIZE = 8u;
public static const uint SURFEL_HASH_MASK_SIZE = 4u;
public static const uint SURFEL_HASH_ENTRY_SIZE = 8u;
public static const uint SURFEL_DATA_INDEX_SIZE = 4u;
public static const uint SURFEL_STACK_HEADER_SIZE = 4u;

// Word (uint) offsets matching std430 header+array buffer layouts
public static const uint SURFEL_GRID_HEADER_WORDS = 12u;
public static const uint SURFEL_GRID_CELL_WORDS = 2u;
public static const uint SURFEL_HASH_MASK_WORDS = 1u;
public static const uint SURFEL_HASH_ENTRY_WORDS = 2u;
public static const uint SURFEL_DATA_INDEX_WORDS = 1u;
public static const uint SURFEL_STACK_HEADER_WORDS = 1u;

public uint surfel_grid_cell_offset(uint cellIndex)
{
    return SURFEL_GRID_HEADER_SIZE + cellIndex * SURFEL_GRID_CELL_SIZE;
}

public uint surfel_grid_cell_word(uint cellIndex)
{
    return SURFEL_GRID_HEADER_WORDS + cellIndex * SURFEL_GRID_CELL_WORDS;
}

public uint surfel_hash_entry_offset(uint entryIndex)
{
    return SURFEL_HASH_MASK_SIZE + entryIndex * SURFEL_HASH_ENTRY_SIZE;
}

public uint surfel_hash_entry_word(uint entryIndex)
{
    return SURFEL_HASH_MASK_WORDS + entryIndex * SURFEL_HASH_ENTRY_WORDS;
}

public uint surfel_grid_data_offset(uint index)
{
    return SURFEL_DATA_INDEX_SIZE + index * 4u;
}

public uint surfel_grid_data_word(uint index)
{
    return SURFEL_DATA_INDEX_WORDS + index;
}

public uint surfel_stack_entry_offset(uint index)
{
    return SURFEL_STACK_HEADER_SIZE + index * 4u;
}

public uint surfel_stack_entry_word(uint index)
{
    return SURFEL_STACK_HEADER_WORDS + index;
}

public surfel_grid_header surfel_grid_header_load(StructuredBuffer<uint> buf)
{
    surfel_grid_header h;
    h.boundsMin = float3(asfloat(buf[0u]), asfloat(buf[1u]), asfloat(buf[2u]));
    h.cellSize = asfloat(buf[3u]);
    h.boundsMax = float3(asfloat(buf[4u]), asfloat(buf[5u]), asfloat(buf[6u]));
    h.maxSurfels = buf[7u];
    h.cellsCount = int3(asint(buf[8u]), asint(buf[9u]), asint(buf[10u]));
    h.currentTimestamp = buf[11u];
    return h;
}

public surfel_grid_header surfel_grid_header_load_rw(RWStructuredBuffer<uint> buf)
{
    surfel_grid_header h;
    h.boundsMin = float3(asfloat(buf[0u]), asfloat(buf[1u]), asfloat(buf[2u]));
    h.cellSize = asfloat(buf[3u]);
    h.boundsMax = float3(asfloat(buf[4u]), asfloat(buf[5u]), asfloat(buf[6u]));
    h.maxSurfels = buf[7u];
    h.cellsCount = int3(asint(buf[8u]), asint(buf[9u]), asint(buf[10u]));
    h.currentTimestamp = buf[11u];
    return h;
}

public void surfel_grid_header_store(RWStructuredBuffer<uint> buf, surfel_grid_header h)
{
    buf[0u] = asuint(h.boundsMin.x);
    buf[1u] = asuint(h.boundsMin.y);
    buf[2u] = asuint(h.boundsMin.z);
    buf[3u] = asuint(h.cellSize);
    buf[4u] = asuint(h.boundsMax.x);
    buf[5u] = asuint(h.boundsMax.y);
    buf[6u] = asuint(h.boundsMax.z);
    buf[7u] = h.maxSurfels;
    buf[8u] = asuint(h.cellsCount.x);
    buf[9u] = asuint(h.cellsCount.y);
    buf[10u] = asuint(h.cellsCount.z);
    buf[11u] = h.currentTimestamp;
}

public surfel_grid_cell surfel_grid_cell_load(StructuredBuffer<uint> buf, uint cellIndex)
{
    const uint baseWord = surfel_grid_cell_word(cellIndex);
    surfel_grid_cell c;
    c.surfelsCount = buf[baseWord];
    c.surfelsBegin = buf[baseWord + 1u];
    return c;
}

public hash_map_entry surfel_hash_entry_load(StructuredBuffer<uint> buf, uint entryIndex)
{
    const uint baseWord = surfel_hash_entry_word(entryIndex);
    hash_map_entry e;
    e.state = buf[baseWord];
    e.id = buf[baseWord + 1u];
    return e;
}
