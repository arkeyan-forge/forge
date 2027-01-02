// frame_rate.h: the pace at 60 and the numbers changed in the scripts.
#include "frame_rate.h"
#include <cstdio>
#include <vector>

namespace
{
    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        if (!ok)
        {
            fprintf(stderr, "FAIL: %s\n", what);
            g_failures++;
        }
    }
    constexpr uint64_t Millisecond = 1'000'000;
}

int main()
{
    using namespace lostislands;
    // 5 ms of work a frame, and a wait that ends 1 ms late: still 60 frames in a second.
    FramePace pace(60);
    uint64_t now = 1'000 * Millisecond;
    pace.Wait(now);
    const uint64_t start = now;
    for (int i = 0; i < 60; i++)
    {
        now += 5 * Millisecond;
        now += pace.Wait(now) + Millisecond;
    }
    Expect(now - start > 995 * Millisecond && now - start < 1'005 * Millisecond, "60 frames a second");
    now += 500 * Millisecond; // a level loads
    Expect(pace.Wait(now) == 0, "no wait after a long frame");
    Expect(pace.Wait(now) > 16 * Millisecond, "and no rush to catch up");

    // The lists move 30 times a second at 60 frames, and in every frame when the game only reaches 30.
    ListPace lists;
    int moves = 0;
    for (int i = 0; i < 60; i++)
        moves += lists.Step(now += 16'666'667 + (i % 2 != 0 ? Millisecond : 0)) ? 1 : 0;
    Expect(moves == 30, "one frame of two");
    Expect(lists.seconds > 0.033f && lists.seconds < 0.035f, "with the time of two frames");
    Expect(lists.Step(now += 33 * Millisecond) && lists.Step(now += 33 * Millisecond), "every slow frame");
    Expect(lists.Step(now + 5'000 * Millisecond) && lists.seconds == 0.1f, "a long stop is cut short");

    // ldarg.0, ldc.r4 2, ldc.i4.s 15, ldc.i4.5, div, ldc.i4.5, ret
    std::vector<uint8_t> code{ 0x02, 0x22, 0x00, 0x00, 0x00, 0x40, 0x1F, 0x0F, 0x1B, 0x5B, 0x1B, 0x2A };
    Expect(ReplaceFloat(code, 2.0f, 1.0f) == 1 && ReplaceFloat(code, 2.0f, 1.0f) == 0, "a float, once");
    Expect(ReplaceInteger(code, 15, 30) == 1 && ReplaceInteger(code, 15, 30) == 0, "an integer, once");
    Expect(ReplaceDivisor(code, 5, 8) == 1 && ReplaceDivisor(code, 5, 8) == 0, "a divisor, once");
    Expect(code == std::vector<uint8_t>{ 0x02, 0x22, 0x00, 0x00, 0x80, 0x3F, 0x1F, 0x1E, 0x1E, 0x5B, 0x1B, 0x2A },
        "nothing else");
    Expect(ReplaceFloat(std::span(code).first(4), 1.0f, 2.0f) == 0, "a method cut short");
    if (g_failures == 0)
        printf("frame rate: ok\n");
    return g_failures == 0 ? 0 : 1;
}
