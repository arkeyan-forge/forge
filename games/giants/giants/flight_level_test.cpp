// Levelling a Skylander in flight (games/giants/giants/flight_level.h): the same at 30 and 60 FPS, never past level, nothing
// to do when level.
#include "flight_level.h"
#include <cstdio>
#include <initializer_list>

namespace
{
    int g_checks, g_failures;

    void Check(bool condition, const char* what, int line)
    {
        g_checks++;
        if (!condition)
        {
            g_failures++;
            fprintf(stderr, "FAIL line %d: %s\n", line, what);
        }
    }
#define CHECK(condition) Check((condition), #condition, __LINE__)

    using giants::Lean;

    bool Near(float a, float b) { return std::fabs(a - b) < 1e-3f; }
    float Angle(Lean lean) { return std::sqrt(lean.pitch * lean.pitch + lean.roll * lean.roll); }

    Lean After(Lean lean, int frames, int fps)
    {
        for (int i = 0; i < frames; i++)
        {
            const Lean next = giants::LevelStep(lean, 1.0f / float(fps));
            CHECK(Angle(next) <= Angle(lean) && next.pitch * lean.pitch >= 0.0f && next.roll * lean.roll >= 0.0f);
            lean = next;
        }
        return lean;
    }
}

int main()
{
    // The take-off of issue #730 (Spyro at 60 FPS): level well within a second at either rate, and exactly level.
    for (int fps : { 30, 60 })
    {
        const Lean level = After({ -2.9f, 7.1f }, fps, fps);
        CHECK(level.pitch == 0.0f && level.roll == 0.0f);
    }
    // On the way, 30 and 60 FPS agree: a tenth of a second takes 12 degrees off, the direction of the lean stays.
    const Lean at30 = After({ -30.0f, 40.0f }, 3, 30), at60 = After({ -30.0f, 40.0f }, 6, 60);
    CHECK(Near(Angle(at30), 38.0f) && Near(at30.pitch, at60.pitch) && Near(at30.roll, at60.roll));
    CHECK(Near(at30.pitch / at30.roll, -0.75f));
    // A step larger than the lean stops at level.
    const Lean stopped = giants::LevelStep({ 1.0f, -1.0f }, 1.0f);
    CHECK(stopped.pitch == 0.0f && stopped.roll == 0.0f);
    // Level, or no time passed: nothing changes.
    const Lean level = giants::LevelStep({ 0.0f, 0.0f }, 1.0f / 60.0f);
    CHECK(level.pitch == 0.0f && level.roll == 0.0f);
    const Lean paused = giants::LevelStep({ 3.0f, 4.0f }, 0.0f);
    CHECK(paused.pitch == 3.0f && paused.roll == 4.0f);
    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
