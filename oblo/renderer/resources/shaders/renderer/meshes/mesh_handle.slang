module mesh_handle;

import oblo_gen;
import renderer.instances;

public struct mesh_handle
{
    public uint value;
};

public static const instance_slot<mesh_handle> MeshHandles = { oblo.gen.i_MeshHandles };
