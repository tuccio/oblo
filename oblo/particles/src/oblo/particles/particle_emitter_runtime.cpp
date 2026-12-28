#include <oblo/particles/particle_emitter_runtime.hpp>

#include <algorithm>
#include <cmath>

namespace oblo
{
    void particle_emitter_runtime::reset()
    {
        m_elapsedTime = 0.f;
        m_totalTime = 0.f;
        m_spawnAccumulator = 0.f;
        m_pendingBurstCount = 0;
    }

    void particle_emitter_runtime::trigger_burst(u32 count)
    {
        m_pendingBurstCount += count;
    }

    particle_emitter_step_result particle_emitter_runtime::step(
        const particle_emitter_settings& emitter, u32 capacity, f32 deltaTime)
    {
        particle_emitter_step_result result;
        result.totalTime = m_totalTime;

        if (!emitter.playing || deltaTime <= 0.f || capacity == 0)
        {
            return result;
        }

        const f32 prevElapsed = m_elapsedTime;
        f32 nextElapsed = prevElapsed + deltaTime;
        m_totalTime += deltaTime;

        u32 burstSpawn = m_pendingBurstCount;
        m_pendingBurstCount = 0;

        auto accumulateBursts = [&](f32 rangeStart, f32 rangeEnd)
        {
            for (const auto& burst : emitter.bursts)
            {
                if (burst.count > 0 && burst.timeOffset >= rangeStart && burst.timeOffset < rangeEnd)
                {
                    burstSpawn += burst.count;
                }
            }
        };

        if (emitter.duration > 0.f)
        {
            if (emitter.looping)
            {
                while (nextElapsed >= emitter.duration)
                {
                    accumulateBursts(m_elapsedTime, emitter.duration);
                    nextElapsed -= emitter.duration;
                    m_elapsedTime = 0.f;
                }

                accumulateBursts(m_elapsedTime, nextElapsed);
                m_elapsedTime = nextElapsed;
            }
            else
            {
                const f32 clampedEnd = std::min(nextElapsed, emitter.duration);
                accumulateBursts(prevElapsed, clampedEnd);
                m_elapsedTime = clampedEnd;
            }
        }
        else
        {
            accumulateBursts(prevElapsed, nextElapsed);
            m_elapsedTime = nextElapsed;
        }

        if (emitter.spawnRate > 0.f)
        {
            const bool active = emitter.looping || emitter.duration <= 0.f || prevElapsed < emitter.duration;

            if (active)
            {
                m_spawnAccumulator += emitter.spawnRate * deltaTime;
            }
        }

        const u32 rateSpawn = static_cast<u32>(std::floor(m_spawnAccumulator));
        m_spawnAccumulator -= static_cast<f32>(rateSpawn);

        result.spawnCount = std::min(capacity, rateSpawn + burstSpawn);
        result.totalTime = m_totalTime;
        return result;
    }
}
