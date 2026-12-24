import surfels.surfel_data;

[[vk::binding(SURFEL_RAY_COUNTER_BINDING, 0)]]
RWStructuredBuffer<uint> b_RayCounter;

[shader("compute")]
[numthreads(1, 1, 1)]
void main()
{
    b_RayCounter[0] = 0u;
    b_RayCounter[1] = 1u;
    b_RayCounter[2] = 1u;
}
