import renderer.config;
import surfels.surfel_data;

[[vk::binding(SURFEL_STACK_BINDING, 0)]]
RWStructuredBuffer<uint> b_SurfelsStack;
[[vk::binding(SURFEL_STACK_COUNTER_BINDING, 0)]]
RWStructuredBuffer<int> b_SurfelsStackCounter;
[[vk::binding(SURFEL_SPAWN_DATA_BINDING, 0)]]
RWStructuredBuffer<surfel_spawn_data> b_SurfelsSpawnData;
[[vk::binding(SURFEL_DATA_BINDING, 0)]]
RWStructuredBuffer<surfel_data> b_SurfelsData;
[[vk::binding(SURFEL_LIGHTING_DATA_IN_BINDING, 0)]]
RWStructuredBuffer<surfel_lighting_data> b_InSurfelsLighting;
[[vk::binding(SURFEL_LIGHTING_DATA_OUT_BINDING, 0)]]
RWStructuredBuffer<surfel_lighting_data> b_OutSurfelsLighting;
[[vk::binding(SURFEL_LIGHT_ESTIMATOR_DATA_BINDING, 0)]]
RWStructuredBuffer<surfel_light_estimator_data> b_OutSurfelsLightEstimator;

struct push_constants
{
    uint maxSurfels;
};

[[vk::push_constant]]
push_constants c_PushConstants;

[shader("compute")]
[numthreads(oblo.subgroup_size, 1, 1)]
void main(uint3 dispatchThreadId: SV_DispatchThreadID)
{
    const uint id = dispatchThreadId.x;

    if (id == 0u)
    {
        b_SurfelsStackCounter[0] = int(c_PushConstants.maxSurfels);
    }

    if (id >= c_PushConstants.maxSurfels)
    {
        return;
    }

    b_SurfelsStack[id] = id;
    b_SurfelsSpawnData[id] = surfel_spawn_data_invalid();
    b_SurfelsData[id] = surfel_data_invalid();
    b_InSurfelsLighting[id] = surfel_lighting_data_new();
    b_OutSurfelsLighting[id] = surfel_lighting_data_new();
    b_OutSurfelsLightEstimator[id] = surfel_light_estimator_data_new();
}
