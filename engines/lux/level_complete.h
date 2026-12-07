#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

struct PPCContext;

// The test-only level end [Lux] (docs/engines/lux/level_complete.md): which lux::LevelTrigger to fire, and when. A
// story level holds one trigger that completes it and leads elsewhere (the hub); firing it runs the game's own end of
// the level (completion in the save, the results, the next level). Levels are named by their CRC-32.
namespace lux
{
    class LevelComplete
    {
    public:
        // Triggers kept (the newest): a level loads a few.
        static constexpr size_t Kept = 32;

        // Whether the game may end the level now: not paused, the hero's controls free (no cinematic).
        struct Free
        {
            bool ready;
        };

        // `delay`: seconds from a level's first frame to its end; 0 or less: off.
        explicit LevelComplete(double delay) : m_delay(delay) {}

        bool On() const { return m_delay > 0.0; }

        // A trigger's fields were loaded: where it leads, whether it completes the level, and the level manager's
        // current and asked-for levels then (0: none asked for).
        void Loaded(uint32_t trigger, uint32_t next, bool completes, uint32_t current, uint32_t requested)
        {
            if (!On() || !completes || next == 0)
                return;
            m_triggers[m_count % Kept] = { trigger, next, requested != 0 ? requested : current };
            m_count++;
        }

        // One frame in `level` at `now` seconds: the trigger to fire now, 0 for none. Each level visit fires once.
        uint32_t Frame(uint32_t level, double now, Free free)
        {
            if (!On())
                return 0;
            if (level != m_level)
            {
                m_level = level;
                m_since = now;
                m_fired = false;
            }
            if (m_fired || now - m_since < m_delay || !free.ready)
                return 0;
            size_t kept = m_count < Kept ? m_count : Kept;
            for (size_t i = 0; i < kept; i++)
            {
                Trigger& trigger = m_triggers[(m_count - 1 - i) % Kept];
                if (trigger.address != 0 && trigger.level == level && trigger.next != level)
                {
                    m_fired = true;
                    uint32_t address = trigger.address;
                    trigger.address = 0;
                    return address;
                }
            }
            return 0;
        }

    private:
        struct Trigger
        {
            uint32_t address = 0, next = 0, level = 0;
        };

        double m_delay;
        std::array<Trigger, Kept> m_triggers{};
        size_t m_count = 0;
        uint32_t m_level = 0;
        double m_since = 0.0;
        bool m_fired = false;
    };

    // One frame on the game's thread, after its UI has read the pads (level_complete.cpp; a no-op without
    // ARKEYAN_LEVEL_COMPLETE).
    void LevelCompleteFrame(PPCContext& ctx, uint8_t* base);
}
