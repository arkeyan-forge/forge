#include "netplay/clock.h"
#include "host/env.h"
#include "netplay/events.h"
#include "netplay/scheduler.h"
#include <algorithm>
#include <string_view>

namespace netplay
{
    Clock g_clock;

    const bool g_enabled = [] {
        // The mode is fixed at process launch, before any environment mutation on host threads.
        const char* value = arkeyanenv::Get("ARKEYAN_NETPLAY_DETERMINISTIC");
        return value && std::string_view(value) == "1";
    }();

    void Clock::Advance(uint32_t presentInterval)
    {
        const uint64_t interval = presentInterval == 0 || (presentInterval & 0x80000000u) ? 1 : presentInterval;
        m_parts.store((Steps() + interval) * BlankParts, std::memory_order_release);
    }

    void Clock::NextPart()
    {
        m_parts.fetch_add(1, std::memory_order_release);
        Hook();
    }

    void Clock::Hook() const
    {
        if (const auto hook = m_advanceHook.load(std::memory_order_acquire))
            hook();
    }

    uint64_t Clock::Elapsed() const
    {
        constexpr uint64_t PerSecond = 60 * BlankParts;
        const uint64_t parts = Parts();
        return (parts / PerSecond) * 10000000 + (parts % PerSecond) * 10000000 / PerSecond + Idle();
    }

    void Clock::AdvanceTo(uint64_t elapsed)
    {
        const uint64_t now = Elapsed();
        if (elapsed > now)
        {
            m_idle.fetch_add(elapsed - now, std::memory_order_release);
            Hook();
        }
    }

    uint64_t ReadCursor::Read(uint64_t steps)
    {
        if (frame != steps)
        {
            frame = steps;
            reads = 0;
        }
        const uint64_t value = steps * (TimeBaseFrequency / 60) + ++reads;
        last = std::max(value, last + 1);
        return last;
    }

    uint64_t ReadTimeBase()
    {
        if (Cooperative())
            GuestScheduler().TimeBaseRead();
        thread_local ReadCursor cursor;
        CountEvent(Counter::TimeBase);
        const uint64_t parts = g_clock.Parts();
        return cursor.Read(parts / Clock::BlankParts) +
               parts % Clock::BlankParts * (TimeBaseFrequency / 60 / Clock::BlankParts) +
               g_clock.Idle() / 10000000 * TimeBaseFrequency + g_clock.Idle() % 10000000 * TimeBaseFrequency / 10000000;
    }
}
