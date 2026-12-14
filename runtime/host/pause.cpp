#include "host/pause.h"
#include <chrono>
#include <cstdio>

namespace hostpause
{
    namespace
    {
        std::atomic<bool> g_paused{ false };
        Clock g_timeBase, g_systemTime, g_steady;

        uint64_t RawSystemTime()
        {
            constexpr uint64_t UnixEpochAsFileTime = 116444736000000000ull;
            return UnixEpochAsFileTime + uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                             std::chrono::system_clock::now().time_since_epoch())
                                                 .count()) /
                                             100;
        }

        uint64_t RawSteady()
        {
            return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now().time_since_epoch())
                    .count());
        }
    }

    void Set(bool paused, uint64_t timeBase)
    {
        if (g_paused.load(std::memory_order_relaxed) == paused)
            return;
        const uint64_t systemTime = RawSystemTime(), steady = RawSteady();
        if (paused)
        {
            g_timeBase.Pause(timeBase);
            g_systemTime.Pause(systemTime);
            g_steady.Pause(steady);
        }
        else
        {
            g_timeBase.Resume(timeBase);
            g_systemTime.Resume(systemTime);
            g_steady.Resume(steady);
        }
        g_paused.store(paused, std::memory_order_release);
        fprintf(stderr, "[pause] %s\n", paused ? "the game is paused" : "the game resumes");
    }

    bool Paused() { return g_paused.load(std::memory_order_acquire); }

    uint64_t TimeBase(uint64_t raw) { return g_timeBase.Read(raw); }
    uint64_t SystemTime(uint64_t raw) { return g_systemTime.Read(raw); }
    uint64_t Steady(uint64_t raw) { return g_steady.Read(raw); }
}
