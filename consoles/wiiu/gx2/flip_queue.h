#pragma once

// The console's vertical blank and buffer flips, on the host's clock (no GPU here: unit tested).
#include <algorithm>
#include <cstdint>
#include <deque>

namespace wiiu::gx2
{
    // Swaps asked and shown. A swap is shown at the first vertical blank after it, and `interval` blanks at least after
    // the one before. Times are in ticks of `ticksPerSecond`.
    class FlipQueue
    {
    public:
        explicit FlipQueue(uint64_t ticksPerSecond) : m_ticksPerSecond(ticksPerSecond) {}

        void SetInterval(uint32_t blanks) { m_interval = std::max(blanks, 1u); }
        // 0: the game's own interval at 60 blanks a second.
        void SetFrameRate(uint32_t fps)
        {
            m_overrideInterval = fps == 0 ? 0 : std::max(60 / fps, 1u);
            m_rate = fps == 0 ? 60 : fps * m_overrideInterval;
        }

        uint64_t Blank(uint64_t now) const { return Scale(now, m_rate, m_ticksPerSecond); }
        // Rounded up: Blank(BlankTime(n)) is n.
        uint64_t BlankTime(uint64_t blank) const
        {
            return blank / m_rate * m_ticksPerSecond + (blank % m_rate * m_ticksPerSecond + m_rate - 1) / m_rate;
        }
        // Ticks from `now` to the next blank, 1 at least.
        uint64_t UntilNextBlank(uint64_t now) const { return BlankTime(Blank(now) + 1) - now; }

        void Swap(uint64_t now)
        {
            Update(now);
            // Kept as a time: the blanks are numbered anew when the rate changes.
            const uint32_t interval = m_overrideInterval != 0 ? m_overrideInterval : m_interval;
            const uint64_t next = Blank(now) + 1;
            m_lastFlip = BlankTime(m_swaps == 0 ? next : std::max(next, Blank(m_lastFlip) + interval));
            m_pending.push_back(m_lastFlip);
            m_swaps++;
        }
        void Update(uint64_t now)
        {
            while (!m_pending.empty() && m_pending.front() <= now)
            {
                m_shown = m_pending.front();
                m_pending.pop_front();
                m_flips++;
            }
        }

        uint32_t Swaps() const { return m_swaps; }
        uint32_t Flips() const { return m_flips; }
        uint64_t LastFlipTime() const { return m_shown; }

    private:
        static uint64_t Scale(uint64_t value, uint64_t to, uint64_t from)
        {
            return value / from * to + value % from * to / from;
        }

        uint64_t m_ticksPerSecond;
        uint32_t m_interval = 1, m_overrideInterval = 0, m_rate = 60;
        uint32_t m_swaps = 0, m_flips = 0;
        uint64_t m_lastFlip = 0, m_shown = 0;
        std::deque<uint64_t> m_pending;
    };
}
