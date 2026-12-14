#pragma once

// The game paused by the host while the Toy Box is open over it (ToyboxPausesGame) (docs/runtime/host/toybox_ux.md, "Pause"): no
// vertical blank, no audio period, and the guest's clocks stand still, so nothing jumps on resume.
#include <atomic>
#include <cstdint>

namespace hostpause
{
    // A guest clock that stands still while paused: Read gives the raw time less the time spent paused. One writer
    // (Pause, Resume); any number of readers.
    class Clock
    {
    public:
        void Pause(uint64_t now)
        {
            m_pausedAt = now;
            m_frozen.store(now - m_skipped.load(std::memory_order_relaxed), std::memory_order_release);
        }
        void Resume(uint64_t now)
        {
            // The skipped time first: a reader that sees the clock running must see it too.
            m_skipped.store(m_skipped.load(std::memory_order_relaxed) + (now - m_pausedAt), std::memory_order_release);
            m_frozen.store(Running, std::memory_order_release);
        }
        uint64_t Read(uint64_t now) const
        {
            const uint64_t frozen = m_frozen.load(std::memory_order_acquire);
            return frozen != Running ? frozen : now - m_skipped.load(std::memory_order_acquire);
        }

    private:
        static constexpr uint64_t Running = ~0ull;
        std::atomic<uint64_t> m_frozen{ Running };
        std::atomic<uint64_t> m_skipped{ 0 };
        uint64_t m_pausedAt = 0;
    };

    // The host loop, every frame: pause or resume the game. `timeBase`: PlatformReadTimeBase() now.
    void Set(bool paused, uint64_t timeBase);
    bool Paused();

    // The guest's clocks with the paused time taken out: the time base counter, the system time (100 ns since 1601),
    // and steady_clock nanoseconds.
    uint64_t TimeBase(uint64_t raw);
    uint64_t SystemTime(uint64_t raw);
    uint64_t Steady(uint64_t raw);
}
