#pragma once

#include <oblo/core/types.hpp>
#include <oblo/particles/particle_types.hpp>

namespace oblo
{
    struct particle_emitter_step_result
    {
        u32 spawnCount{0};
        f32 totalTime{0.f};
    };

    class particle_emitter_runtime
    {
    public:
        void reset();
        void trigger_burst(u32 count);

        particle_emitter_step_result step(const particle_emitter_settings& emitter, u32 capacity, f32 deltaTime);

        f32 get_elapsed_time() const noexcept
        {
            return m_elapsedTime;
        }

        f32 get_total_time() const noexcept
        {
            return m_totalTime;
        }

    private:
        f32 m_elapsedTime{0.f};
        f32 m_totalTime{0.f};
        f32 m_spawnAccumulator{0.f};
        u32 m_pendingBurstCount{0};
    };
}
