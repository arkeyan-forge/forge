// The console's clock: ticks of a quarter of the bus clock, the 64-bit time counted from 2000-01-01 in local time.
#include "wiiu/coreinit/thread.h"
#include "host/pause.h"
#include <ctime>
#include <thread>

namespace wiiu
{
    namespace
    {
        // Ticks to nanoseconds: 62.15625 MHz is 1989 ticks every 32000 ns.
        constexpr uint64_t TickParts = 1989, NsParts = 32000;
        static_assert(TimeBaseClock * NsParts == TickParts * 1000000000);

        constexpr std::chrono::sys_days Epoch = std::chrono::year(2000) / 1 / 1;

        // The local time in ticks since the epoch.
        uint64_t LocalTicks()
        {
            using namespace std::chrono;
            const auto now = system_clock::now();
            const std::time_t seconds = system_clock::to_time_t(now);
            const std::tm local = *std::localtime(&seconds); // before any other thread runs
            const sys_days day = year(local.tm_year + 1900) / (local.tm_mon + 1) / local.tm_mday;
            const auto since =
                day - Epoch + hours(local.tm_hour) + minutes(local.tm_min) + std::chrono::seconds(local.tm_sec);
            const auto part = duration_cast<nanoseconds>(now - system_clock::from_time_t(seconds)).count();
            return uint64_t(duration_cast<std::chrono::seconds>(since).count()) * TimeBaseClock +
                   uint64_t(part) * TickParts / NsParts;
        }

        uint64_t SteadyNs()
        {
            using namespace std::chrono;
            return uint64_t(duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count());
        }

        struct Start
        {
            uint64_t ns = SteadyNs();
            uint64_t ticks = LocalTicks();
        };
        const Start g_start;
    }

    // Stands still while the Toy Box pauses the game.
    uint64_t Now() { return g_start.ticks + (hostpause::Steady(SteadyNs()) - g_start.ns) * TickParts / NsParts; }

    WIIU_EXPORT(OSGetTime) { Return64(ctx, Now()); }
    WIIU_EXPORT(OSGetTick) { Return(ctx, uint32_t(Now())); }

    // OSTicksToCalendarTime(ticks in r3:r4, OSCalendarTime*): ten words.
    WIIU_EXPORT(OSTicksToCalendarTime)
    {
        using namespace std::chrono;
        const int64_t ticks = int64_t(Arg64(ctx, base, 0));
        int64_t seconds = ticks / int64_t(TimeBaseClock), part = ticks % int64_t(TimeBaseClock);
        if (part < 0)
        {
            part += int64_t(TimeBaseClock);
            seconds--;
        }
        const auto time = Epoch + std::chrono::seconds(seconds);
        const auto day = floor<days>(time);
        const year_month_day date(day);
        const hh_mm_ss clock(time - day);
        const uint32_t microseconds = uint32_t(uint64_t(part) * NsParts / TickParts / 1000);
        const uint32_t fields[] = { uint32_t(clock.seconds().count()), uint32_t(clock.minutes().count()),
            uint32_t(clock.hours().count()), unsigned(date.day()), unsigned(date.month()) - 1,
            uint32_t(int(date.year())), weekday(day).c_encoding(),
            uint32_t((day - sys_days(date.year() / 1 / 1)).count()), microseconds / 1000, microseconds % 1000 };
        for (uint32_t i = 0; i < std::size(fields); i++)
            g_memory.Write<uint32_t>(ctx.r5.u32 + i * 4, fields[i]);
    }

    WIIU_EXPORT(OSSleepTicks)
    {
        const int64_t ticks = int64_t(Arg64(ctx, base, 0));
        if (ticks <= 0)
            return;
        const std::chrono::nanoseconds time(ticks / int64_t(TickParts) * int64_t(NsParts) +
                                            ticks % int64_t(TickParts) * int64_t(NsParts) / int64_t(TickParts));
        // The host's sleep lasts a millisecond at least; the job queues ask for a few microseconds between two tries.
        if (time > std::chrono::microseconds(100))
            std::this_thread::sleep_for(time);
        else
            for (const auto end = std::chrono::steady_clock::now() + time; std::chrono::steady_clock::now() < end;)
                std::this_thread::yield();
    }

    // OSSystemInfo: the clocks, the time at start, the caches, the core-to-bus ratio.
    WIIU_EXPORT(OSGetSystemInfo)
    {
        static const uint32_t info = [] {
            const uint32_t address = g_memory.SystemAlloc(0x20);
            g_memory.Write<uint32_t>(address, uint32_t(BusClock));
            g_memory.Write<uint32_t>(address + 0x04, uint32_t(CoreClock));
            g_memory.Write<uint64_t>(address + 0x08, g_start.ticks);
            g_memory.Write<uint32_t>(address + 0x10, 512 << 10); // each core's second-level cache
            g_memory.Write<uint32_t>(address + 0x14, 2 << 20);
            g_memory.Write<uint32_t>(address + 0x18, 512 << 10);
            g_memory.Write<float>(address + 0x1C, float(CoreClock) / float(BusClock));
            return address;
        }();
        Return(ctx, info);
    }
}
