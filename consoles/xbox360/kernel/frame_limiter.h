#pragma once

#include <cstdint>

// The vertical blanks a frame swapped with `presentInterval` is shown for at the player's fps limit: D3DPRESENT_INTERVAL
// DEFAULT (0) and ONE one blank, TWO and FOUR that many, IMMEDIATE (0x80000000) and THREE (which D3D sends as immediate,
// sub_822A9088) none. At 60 a title's interval 2 (NGL, sub_82631EA8) is shown at every blank; at 30 a game that presents
// at every blank by itself (Giants) is shown every second blank. Online, the guest's time advances by these blanks, the
// time the frame really stays on screen: by the interval asked, Giants at 30 counted half the time that passed.
inline uint32_t FlipBlanks(uint32_t presentInterval, uint32_t fpsLimit, bool presentsAtEveryBlank)
{
    uint32_t blanks = presentInterval <= 1 ? 1 : presentInterval == 2 || presentInterval == 4 ? presentInterval : 0;
    if (fpsLimit == 60 && blanks == 2)
        return 1;
    if (fpsLimit == 30 && blanks == 1 && presentsAtEveryBlank)
        return 2;
    return blanks;
}

// The host's frame rate limiter (docs/runtime/xbox360/video_vblank.md, "Above 60"): the guest's vertical blank stays 60 Hz,
// and a frame is shown no earlier than one period after the previous one. Times are nanoseconds on any steady clock; the
// clock and the sleep are passed in, so a test runs it without waiting.
class FrameLimiter
{
public:
    // 0: no limit.
    void SetRate(uint32_t fps)
    {
        m_fps = fps;
        m_period = fps == 0 ? 0 : 1'000'000'000ull / fps;
        m_due = 0;
    }

    uint32_t Rate() const { return m_fps; }

    // The time the frame that reached its swap at `now` may be shown at (`now` itself when it is late). A frame more than
    // a period late starts a new schedule at `now` instead of showing the next ones in a burst to catch up.
    uint64_t Due(uint64_t now)
    {
        if (m_period == 0)
            return now;
        uint64_t due = m_due == 0 || now > m_due + m_period ? now : m_due;
        m_due = due + m_period;
        return due;
    }

    // Waits until `due`: sleeps while more than `spin` ns remain, then spins, since a sleep wakes up a millisecond late.
    template <class Now, class Sleep>
    static void WaitUntil(uint64_t due, uint64_t spin, Now now, Sleep sleep)
    {
        for (uint64_t t = now(); t < due; t = now())
            if (due - t > spin)
                sleep(due - t - spin);
    }

private:
    uint32_t m_fps = 0;
    uint64_t m_period = 0;
    uint64_t m_due = 0; // when the next frame may be shown
};
