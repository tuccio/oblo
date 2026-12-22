module config;

import oblo_gen;

// Engine-provided constants populated by the in-memory oblo_gen module in pass_manager.
public namespace oblo
{
    public static const uint subgroup_size = oblo.gen.subgroup_size;
}
