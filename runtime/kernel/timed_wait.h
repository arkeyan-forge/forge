#pragma once

#include <chrono>
#if defined(_WIN32)
#include <winapifamily.h>
#if WINAPI_FAMILY_PARTITION(WINAPI_PARTITION_DESKTOP)
#define ARKEYAN_TIMED_WAIT_ROUNDED_DOWN
#endif
#endif

namespace kernel
{
    // The time to give std::condition_variable::wait_until so that it sleeps until `deadline`. On Windows the C++ library
    // cuts the time left to whole milliseconds, and a wait of 0 ms returns at once: the last millisecond of every timed
    // wait was a busy loop, so a thread that waits 1 ms at a time (the Alchemy job workers) kept a core busy. One more
    // millisecond rounds it up instead. Check the clock before waiting: a deadline already past would sleep too.
    // Not in a UWP app, whose timer ticks every 15.6 ms (PlatformInit): the loop is what makes a short wait short there.
    template <typename Duration>
    std::chrono::time_point<std::chrono::steady_clock, Duration> SleepUntil(
        std::chrono::time_point<std::chrono::steady_clock, Duration> deadline)
    {
#if defined(ARKEYAN_TIMED_WAIT_ROUNDED_DOWN)
        return deadline + std::chrono::milliseconds(1);
#else
        return deadline;
#endif
    }
}
