#ifndef OBLO_INCLUDE_PATHTRACING_PATHTRACING
#define OBLO_INCLUDE_PATHTRACING_PATHTRACING

struct pathtracing_payload
{
    vec3 radiance;
    vec3 throughput;

    vec3 primaryAlbedo;
    vec3 primaryEmissive;
    vec3 primaryPositionWS;
    vec3 primaryNormalWS;
    float primaryRoughness;
    bool primaryHit;

    vec3 origin;
    vec3 direction;

    float hitDistance;
    uint depth;
    uint seed;

    bool done;
};

#endif
