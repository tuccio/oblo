module compute_utility;

public uint3 get_num_workgroups()
{
    return spirv_asm
    {
        result:$$uint3 = OpLoad builtin(NumWorkgroups:uint3);
    };
}

public uint calculate_global_invocation_index(uint3 dispatchThreadId, uint3 workgroupSize)
{
    const uint3 numWorkgroups = get_num_workgroups();
    const uint width = numWorkgroups.x * workgroupSize.x;
    const uint height = numWorkgroups.y * workgroupSize.y;
    return dispatchThreadId.x + dispatchThreadId.y * width + dispatchThreadId.z * width * height;
}
