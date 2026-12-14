#include "kernel/objects.h"
#include "host/pause.h"
#include "netplay/clock.h"
#include "platform/platform.h"
#include <chrono>
#include <thread>
#include <ppc_config.h>
#include <ppc_context.h>

namespace
{
    constexpr uint32_t TitleProcess = 1;
}

void StartTimeStampBundle(uint32_t bundle)
{
    if (netplay::Enabled())
    {
        netplay::SetTimeStampBundle(bundle);
        return;
    }
    // KeTimeStampBundle: u64 InterruptTime (100 ns since boot), u64 SystemTime, u32 TickCount (ms since boot).
    std::thread([bundle] {
        auto steady = [] {
            return std::chrono::nanoseconds(
                hostpause::Steady(uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
                    std::chrono::steady_clock::now().time_since_epoch())
                        .count())));
        };
        const auto boot = steady();
        auto next = std::chrono::steady_clock::now();
        while (true)
        {
            auto sinceBoot = steady() - boot;
            g_memory.Write<uint64_t>(
                bundle + 0x0, std::chrono::duration_cast<std::chrono::nanoseconds>(sinceBoot).count() / 100);
            g_memory.Write<uint64_t>(bundle + 0x8, GuestSystemTime());
            g_memory.Write<uint32_t>(
                bundle + 0x10, uint32_t(std::chrono::duration_cast<std::chrono::milliseconds>(sinceBoot).count()));
            next += std::chrono::milliseconds(1);
            std::this_thread::sleep_until(next);
        }
    }).detach();
}

PPC_FUNC(__imp__KeGetCurrentProcessType) { ctx.r3.u64 = TitleProcess; }

PPC_FUNC(__imp__KeSetCurrentProcessType) {}

PPC_FUNC(__imp__KeQuerySystemTime) { g_memory.Write<uint64_t>(ctx.r3.u32, GuestSystemTime()); }

PPC_FUNC(__imp__KeQueryPerformanceFrequency)
{
    ctx.r3.u64 = netplay::Enabled() ? netplay::TimeBaseFrequency : PlatformTimeBaseFrequency();
}
