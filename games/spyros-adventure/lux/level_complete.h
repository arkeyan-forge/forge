#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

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

        // A trigger's mode (+76) when it is a Heroic Challenge's won exit: firing it records the win on the figure.
        static constexpr uint32_t ChallengeWon = 1;

        // A trigger's fields were loaded: where it leads, whether it completes the level, the level manager's current
        // and asked-for levels then (0: none asked for), and its mode.
        void Loaded(
            uint32_t trigger, uint32_t next, bool completes, uint32_t current, uint32_t requested, uint32_t mode = 0)
        {
            if (!On() || !completes || next == 0)
                return;
            m_triggers[m_count % Kept] = { trigger, next, requested != 0 ? requested : current, mode };
            m_count++;
        }

        // The story as one chain: `levels` is the hub, then the chapters in story order. In the hub the chapter after
        // the last one ended is loaded (the first chapter when none has); after the last chapter the chain stops.
        // `wait`: seconds in the hub before that (0 or less: `delay`), so a chapter can last longer than the hub's wait.
        void Chain(std::vector<uint32_t> levels, double wait = 0.0)
        {
            m_chain = std::move(levels);
            m_wait = wait > 0.0 ? wait : m_delay;
        }

        // What one frame does: fire a trigger, or switch to a level (the chain, from the hub). Zero: nothing.
        struct Action
        {
            uint32_t trigger = 0, level = 0;
        };

        // One frame in `level` at `now` seconds. Each level visit acts once.
        Action Frame(uint32_t level, double now, Free free)
        {
            if (!On())
                return {};
            if (level != m_level)
            {
                m_level = level;
                m_since = now;
                m_fired = false;
            }
            if (m_fired || !free.ready)
                return {};
            if (m_chain.size() > 1 && level == m_chain[0])
            {
                if (now - m_since < m_wait)
                    return {};
                m_fired = true;
                if (m_ended == 0)
                    return { 0, m_chain[1] };
                for (size_t i = 1; i + 1 < m_chain.size(); i++)
                    if (m_chain[i] == m_ended)
                        return { 0, m_chain[i + 1] };
                return {};
            }
            if (now - m_since < m_delay)
                return {};
            // A challenge's won exit first, else the newest; the lost one would leave the challenge unwon.
            Trigger* chosen = nullptr;
            size_t kept = m_count < Kept ? m_count : Kept;
            for (size_t i = 0; i < kept; i++)
            {
                Trigger& trigger = m_triggers[(m_count - 1 - i) % Kept];
                if (trigger.address == 0 || trigger.level != level || trigger.next == level)
                    continue;
                if (chosen == nullptr || (trigger.mode == ChallengeWon && chosen->mode != ChallengeWon))
                    chosen = &trigger;
            }
            if (chosen == nullptr)
                return {};
            m_fired = true;
            m_ended = level;
            uint32_t address = chosen->address;
            chosen->address = 0;
            return { address, 0 };
        }

        // A level's CRC-32 from its name ("Level_027"), as the game names levels.
        static constexpr uint32_t Crc(std::string_view name)
        {
            uint32_t crc = 0xFFFFFFFF;
            for (char c : name)
            {
                crc ^= uint8_t(c);
                for (int bit = 0; bit < 8; bit++)
                    crc = (crc >> 1) ^ (0xEDB88320 & (0 - (crc & 1)));
            }
            return ~crc;
        }

    private:
        struct Trigger
        {
            uint32_t address = 0, next = 0, level = 0, mode = 0;
        };

        double m_delay;
        double m_wait = 0.0;
        std::array<Trigger, Kept> m_triggers{};
        size_t m_count = 0;
        uint32_t m_level = 0;
        double m_since = 0.0;
        bool m_fired = false;
        uint32_t m_ended = 0;
        std::vector<uint32_t> m_chain;
    };

    // One frame on the game's thread, after its UI has read the pads (level_complete.cpp; a no-op without
    // ARKEYAN_LEVEL_COMPLETE).
    void LevelCompleteFrame(PPCContext& ctx, uint8_t* base);
}
