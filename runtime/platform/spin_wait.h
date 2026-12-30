#pragma once

// A guest thread spinning until another one gets on (db16cyc). The console gave each its own hardware thread; here the
// other one may be waiting for this one's processor, so a wait that lasts hands it over.
#include <cstdint>

class SpinWait
{
public:
    // One turn of the loop at `now` (nanoseconds); true: give the processor away.
    bool Turn(uint64_t now)
    {
        if (now - m_last > 5'000) // 5 us without a hint: another wait
            m_start = now;
        m_last = now;
        return now - m_start > 20'000;
    }
    // After giving it away: the time spent there is part of the wait.
    void Back(uint64_t now) { m_last = now; }

private:
    uint64_t m_start = 0, m_last = 0;
};
