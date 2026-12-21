module transform;

import oblo_gen;
import renderer.instances;

public struct transform
{
    public float4x4 localToWorld;
    public float4x4 lastFrameLocalToWorld;
    public float4x4 normalMatrix;
};

public static const instance_slot<transform> TransformBuffer = { oblo.gen.i_TransformBuffer };
