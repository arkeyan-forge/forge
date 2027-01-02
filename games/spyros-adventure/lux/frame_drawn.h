#pragma once

#include "netplay/clock.h"
#include "netplay/scheduler.h"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <thread>

namespace lux
{
    // Waits until `drawn` reaches `sent` (frame counters, games/spyros-adventure/lux/patches.cpp).
    // shortcut: gives up after 100 ms (a frame the job never draws), if that is ever seen, wait on the job itself.
    // Online one guest thread runs at a time: the wait hands over, or the job that draws never runs, and its limit is in
    // guest time, the same on both computers.
    inline void WaitFrameDrawn(
        const std::atomic<uint32_t>& drawn, uint32_t sent, netplay::Scheduler& scheduler, const netplay::Clock& clock)
    {
        constexpr auto GiveUp = std::chrono::milliseconds(100);
        const auto ready = [&drawn, sent] { return int32_t(drawn.load() - sent) >= 0; };
        if (ready())
            return;
        if (scheduler.Active())
        {
            using GuestTicks = std::chrono::duration<uint64_t, std::ratio<1, 10'000'000>>; // clock.h: FILETIME units
            scheduler.Block(ready, clock.Elapsed() + std::chrono::duration_cast<GuestTicks>(GiveUp).count());
            return;
        }
        const auto giveUp = std::chrono::steady_clock::now() + GiveUp;
        while (!ready() && std::chrono::steady_clock::now() < giveUp)
            std::this_thread::yield();
    }
}
