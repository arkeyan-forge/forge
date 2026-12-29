// Checks that a timed wait sleeps until its deadline (kernel/timed_wait.h) instead of polling its last millisecond.
// usage: ArkeyanTimedWaitTest
#include "kernel/timed_wait.h"
#include <condition_variable>
#include <cstdio>
#include <mutex>

int main()
{
    using Clock = std::chrono::steady_clock;
    constexpr int Waits = 50;
    std::mutex mutex;
    std::condition_variable sleeper;
    std::unique_lock lock(mutex);
    int wakes = 0, early = 0;
    for (int i = 0; i < Waits; i++)
    {
        const Clock::time_point deadline = Clock::now() + std::chrono::milliseconds(1);
        while (Clock::now() < deadline)
        {
            sleeper.wait_until(lock, kernel::SleepUntil(deadline));
            wakes++;
        }
        early += Clock::now() < deadline;
    }
    // One wake a wait, a few more when the system wakes a thread early; the busy loop made thousands.
    if (wakes > Waits * 4 || early != 0)
    {
        fprintf(stderr, "FAIL %d waits of 1 ms: %d wakes, %d ended early\n", Waits, wakes, early);
        return 1;
    }
    printf("timed wait test: all checks passed (%d waits, %d wakes)\n", Waits, wakes);
    return 0;
}
