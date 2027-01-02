// The tether between Players 3 and 4 and the others in Spyro's Adventure (games/spyros-adventure/ssa/tether.h). Made-up places, no game
// data: ./ArkeyanSsaTetherTest
#include "tether.h"
#include <cstdio>
#include <initializer_list>

using namespace ssatether;

namespace
{
    int g_checks = 0, g_failures = 0;
    void Check(bool ok, const char* what)
    {
        g_checks++;
        if (!ok)
        {
            fprintf(stderr, "FAIL: %s\n", what);
            g_failures++;
        }
    }
}

int main()
{
    const Spot p1{ 10, 20, 5 };
    Spot now[4] = { p1, { 10, 25, 5 }, { 25, 20, 5 }, {} };
    const bool in[4] = { true, true, true, false };
    Check(HeldBy(now, in, 2, { 24.8f, 20, 5 }) == -1, "within the stop: left alone");
    now[2] = { 10 + LeashStop + 0.3f, 20, 5.2f };
    Check(HeldBy(now, in, 2, { 10 + LeashStop - 0.1f, 20, 5 }) == 0, "Player 3 walking past the stop: held");
    Check(HeldBy(now, in, 0, { 10.2f, 20, 5 }) == 2, "Player 1 walking away from Player 3: held too");
    Check(HeldBy(now, in, 2, { 10 + LeashStop + 0.5f, 20, 5 }) == -1, "coming back is free");
    const Spot two[4] = { p1, { 10 + LeashStop + 0.3f, 20, 5 }, {}, {} };
    const bool onlyTwo[4] = { true, true, false, false };
    Check(HeldBy(two, onlyTwo, 1, { 10 + LeashStop - 0.1f, 20, 5 }) == -1, "Players 1 and 2: the game's pull");

    now[2] = { 10 + LostAcross + 6, 20, 5 };
    Check(LostFrom(now, in, 2) == 0, "too far from everyone: put by the nearest");
    now[1] = { 10 + LostAcross + 2, 22, 5 };
    Check(LostFrom(now, in, 2) == -1, "near Player 2: not lost");
    now[2] = { 12, 20, 5 - LostHeight - 1 };
    now[1] = { 12, 22, 5 };
    Check(LostFrom(now, in, 2) == 0, "fell below everyone: lost");

    Check(!Warped({ 0, 0, 0 }, { 0.3f, 0, 0 }, 1.0f / 30) && !Warped({ 0, 0, 0 }, { 2, 0, 0 }, 0.2f),
        "a walk, a hitch: not the game's move");
    Check(Warped({ 0, 0, 0 }, { 30, 0, 0 }, 1.0f / 30), "a warp");

    Flight f;
    const float step = 1.0f / 30;
    Check(!Flying(f, 5, 0, step, 1.0f) && !Flying(f, 5.1f, 0.1f, step, 1.03f), "walking up a slope: not flying");
    bool jumped = false;
    float z = 5.1f;
    for (const float rise : { 0.5f, 0.45f, 0.4f, 0.3f, 0.2f, 0.1f, 0.f, -0.1f, -0.2f, -0.3f, -0.4f, -0.5f })
        jumped = jumped || Flying(f, z += rise, rise, step, 1.1f);
    Check(!jumped, "a jump (some 3 up): not flying");
    Flying(f, z, 0, step, 1.9f);
    Check(!Flying(f, z + 3, 3, step, 2.0f) && Flying(f, z + 7, 4, step, 2.03f), "a launch: flying once well up");
    Check(Flying(f, z + 2, -5, step, 2.5f) && Flying(f, z, 0.01f, step, 3.0f) && !Flying(f, z, 0.01f, step, 3.3f),
        "flying until landed a while");

    const Spot moved[4] = { { 500, 20, 5 }, { 500, 26, 5 }, { 30, 20, 5 }, { 510, 20, 5 } };
    const bool four[4] = { true, true, true, true }, p1Warped[2] = { true, false }, none[2] = {};
    const Spot before[4] = { { 20, 20, 5 }, { 500, 26, 5 }, {}, {} };
    Check(FollowWarp(moved, four, p1Warped, before, 2) == 0, "Player 3 left behind by a warp: follows Player 1");
    Check(FollowWarp(moved, four, p1Warped, before, 3) == -1, "Player 4 near them: stays");
    Check(FollowWarp(moved, four, none, before, 2) == -1, "no warp: no follow");

    const Spot at = Beside(p1, { 10 + LostAcross + 6, 20, 5 });
    Check(std::fabs(at.x - (10 + LandingOffset)) < 0.01f && at.y == 20 && at.z > p1.z, "put beside, above");
    const Spot same = Beside(p1, p1);
    Check(same.x == p1.x && same.y == p1.y, "put on the anchor itself: no division by zero");

    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
