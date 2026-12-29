#pragma once

#include <oblo/core/types.hpp>
#include <oblo/math/vec3.hpp>
#include <oblo/math/vec4.hpp>
#include <oblo/renderer/draw/shader_bytecode.hpp>
#include <oblo/renderer/graph/pins.hpp>

namespace oblo
{
    struct gpu_particle
    {
        vec3 position;
        f32 age;
        vec3 velocity;
        f32 lifetime;
        vec4 color;
        f32 size;
        f32 rotation;
        f32 emissive;
        u32 seed;
        u32 emitterIndex;
        u32 _pad0;
        u32 _pad1;
        u32 _pad2;
    };

    struct gpu_particle_counters
    {
        u32 deadCount;
        u32 aliveCountCurr;
        u32 aliveCountNext;
        u32 spawnCount;
    };

    struct gpu_particle_frame_params
    {
        f32 deltaTime;
        f32 totalTime;
        u32 capacity;
        u32 frameSeed;
        vec3 emitterPosition;
        f32 softFadeDistance;
        u32 spawnCount;
        u32 shape;
        u32 alignment;
        f32 stretchFactor;
        u32 varStride;
        u32 _pad0;
        u32 _pad1;
        u32 _pad2;
    };

    struct gpu_particle_indirect_args
    {
        u32 updateDispatchX;
        u32 updateDispatchY;
        u32 updateDispatchZ;
        u32 _pad0;
        u32 vertexCount;
        u32 instanceCount;
        u32 firstVertex;
        u32 firstInstance;
    };

    struct gpu_particle_spawn_request
    {
        vec3 emitterPosition;
        u32 prefixSumEnd;
        f32 totalTime;
        u32 seed;
        u32 emitterIndex;
        u32 _pad0;
    };

    static_assert(sizeof(gpu_particle) == 80);
    static_assert(sizeof(gpu_particle_counters) == 16);
    static_assert(sizeof(gpu_particle_frame_params) == 64);
    static_assert(sizeof(gpu_particle_indirect_args) == 32);
    static_assert(sizeof(gpu_particle_spawn_request) == 32);
    static_assert(offsetof(gpu_particle_indirect_args, vertexCount) == 16);

    struct particle_emitter_render_item
    {
        pin::buffer paramsBuffer;
        pin::buffer particlesBuffer;
        pin::buffer aliveListBuffer;
        pin::buffer indirectArgsBuffer;
        shader_bytecode vertexBytecode;
        shader_bytecode fragmentBytecode;
        u32 capacity{0};
        bool additive{false};
        bool emitLightIntoFog{false};
    };

    struct particle_emitter_sim_item
    {
        pin::buffer paramsBuffer;
        pin::buffer particlesBuffer;
        pin::buffer deadListBuffer;
        pin::buffer aliveListCurrBuffer;
        pin::buffer aliveListNextBuffer;
        pin::buffer countersBuffer;
        pin::buffer indirectArgsBuffer;
        shader_bytecode spawnBytecode;
        shader_bytecode updateBytecode;
        u32 capacity{0};
        u32 spawnCount{0};
        bool needsInit{false};
    };
}
