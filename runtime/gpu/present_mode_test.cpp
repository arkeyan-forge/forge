// Checks the vsync mode chosen for a refresh rate and the display cadence count (gpu/present_mode.h).
// usage: ArkeyanPresentModeTest
#include "gpu/present_mode.h"
#include <cstdio>

namespace
{
    int g_failures = 0;

#define CHECK(condition)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition);                                               \
            g_failures++;                                                                                              \
        }                                                                                                              \
    } while (0)

    using gpu::presentmode::Choose;
    using gpu::presentmode::Mode;
}

int main()
{
    // Multiples keep FIFO, including the NTSC rates; the others show the newest frame at each refresh.
    for (double hz : { 60.0, 59.94, 120.0, 119.88, 240.0 })
        CHECK(Choose(true, hz, 60) == Mode::Fifo);
    for (double hz : { 75.0, 100.0, 143.98, 144.0, 165.0, 170.0 })
        CHECK(Choose(true, hz, 60) == Mode::Latest);
    CHECK(Choose(true, 60, 30) == Mode::Fifo && Choose(true, 90, 30) == Mode::Fifo &&
          Choose(true, 144, 30) == Mode::Latest);
    CHECK(Choose(true, 144, 120) == Mode::Latest && Choose(true, 240, 120) == Mode::Fifo);
    // More frames than refreshes, no limit, an unknown display: FIFO; vsync off: off.
    CHECK(
        Choose(true, 60, 120) == Mode::Fifo && Choose(true, 144, 0) == Mode::Fifo && Choose(true, 0, 60) == Mode::Fifo);
    CHECK(Choose(false, 144, 60) == Mode::Immediate && Choose(false, 60, 60) == Mode::Immediate);

    // A minimum time on the display only where FIFO shows each frame for two or more refreshes.
    {
        using gpu::presentmode::MinimumPresentSeconds;
        CHECK(MinimumPresentSeconds(true, 120, 60) > 0.016 && MinimumPresentSeconds(true, 120, 60) < 1.0 / 60);
        CHECK(MinimumPresentSeconds(true, 119.88, 60) > 0.016 && MinimumPresentSeconds(true, 60, 30) > 0.032);
        CHECK(MinimumPresentSeconds(true, 60, 60) == 0 && MinimumPresentSeconds(true, 144, 60) == 0);
        CHECK(MinimumPresentSeconds(false, 120, 60) == 0 && MinimumPresentSeconds(true, 120, 0) == 0 &&
              MinimumPresentSeconds(true, 0, 60) == 0);
    }

    // D3D12 statistics: refresh counts. 60 on 144: 2, 2, 3, 2, 3 refreshes (12 in 5 frames); a skipped poll (two frames
    // in one step) is not counted, a repeated one changes nothing.
    {
        gpu::presentmode::Cadence cadence;
        const uint64_t refreshes[] = { 100, 102, 104, 107, 109, 112 };
        for (uint64_t i = 0; i < 6; i++)
        {
            cadence.Add(10 + i, refreshes[i], 0, 0);
            cadence.Add(10 + i, refreshes[i], 0, 0);
        }
        CHECK(cadence.Counted() == 5 && cadence.held[2] == 3 && cadence.held[3] == 2);
        cadence.Add(18, 117, 0, 0);
        CHECK(cadence.Counted() == 5);
        cadence.Add(19, 119, 0, 0);
        CHECK(cadence.held[2] == 4);
        cadence.Clear();
        CHECK(cadence.Counted() == 0);
        cadence.Add(20, 121, 0, 0);
        CHECK(cadence.held[2] == 1);
    }
    // Metal: presented times, 60 on a 120 Hz ProMotion screen: 2 refreshes each; a frame held 4 refreshes or more.
    {
        gpu::presentmode::Cadence cadence;
        const uint64_t refreshNs = 8'333'333;
        for (uint64_t i = 0; i < 10; i++)
            cadence.Add(i, 0, 1'000'000'000 + i * 16'666'667, refreshNs);
        cadence.Add(10, 0, 1'000'000'000 + 9 * 16'666'667 + 50'000'000, refreshNs);
        CHECK(cadence.held[2] == 9 && cadence.held[4] == 1 && cadence.Counted() == 10);
    }
    // Presents that succeed while the display shows no frame, at 30 FPS from `from` to `to` ms.
    {
        using gpu::presentmode::ShownWatch;
        ShownWatch watch;
        uint64_t frames = 0;
        const auto play = [&](uint64_t from, uint64_t to, bool shown, bool visible = true, uint64_t stepMs = 33) {
            uint32_t said = 0;
            for (uint64_t ms = from; ms < to; ms += stepMs)
                said += watch.Presented(ms, frames += shown, visible);
            return said;
        };
        // No frame counted yet: the backend may not count them, so nothing is concluded.
        CHECK(play(1'000, 20'000, false) == 0);
        // Said once, after 5 s; armed again by the next frame shown.
        CHECK(play(20'000, 30'000, true) == 0 && play(30'000, 34'900, false) == 0);
        CHECK(play(34'900, 35'100, false) == 1 && play(35'100, 90'000, false) == 0);
        CHECK(play(90'000, 91'000, true) == 0 && play(91'000, 97'000, false) == 1);
        // A hidden window or a sleeping display: never, and the 5 s start when it is visible again.
        CHECK(play(97'000, 98'000, true) == 0 && play(98'000, 120'000, false, false) == 0);
        CHECK(play(120'000, 124'900, false) == 0 && play(124'900, 125'200, false) == 1);
        // No present for a while (paused, loading), then a present before the display showed the last one.
        CHECK(play(126'000, 127'000, true) == 0 && !watch.Presented(160'000, frames, true));
        CHECK(play(160'033, 164'900, false) == 0);
        // A present every 10 s says nothing of the display; one a second does, and shown they are never reported.
        CHECK(play(170'000, 171'000, true) == 0 && play(180'000, 300'000, false, true, 10'000) == 0);
        CHECK(play(300'000, 330'000, true, true, 1'000) == 0 && play(330'000, 340'000, false, true, 1'000) == 1);
    }
    if (g_failures == 0)
        printf("present mode: all checks passed\n");
    return g_failures == 0 ? 0 : 1;
}
