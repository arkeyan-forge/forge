// The co-op pull's test for Players 3 and 4 (games/ssa/coop_pull.h): the nearest other player, across and in height.
// Made-up places, no game data: ./ArkeyanSsaCoopPullTest
#include "coop_pull.h"
#include <cstdio>

using namespace ssapull;

namespace
{
    int g_checks = 0, g_failures = 0;
#define EXPECT(condition)                                                                                              \
    do                                                                                                                 \
    {                                                                                                                  \
        g_checks++;                                                                                                    \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition);                                               \
            g_failures++;                                                                                              \
        }                                                                                                              \
    } while (0)
}

int main()
{
    constexpr float Reach = 26.5f, Drop = 15.0f;
    // Players 1 and 2 together, Player 3 30 away from Player 1 but 20 from Player 2, Player 4 not in.
    Place places[4] = { { true, 0, 0, 0 }, { true, 10, 0, 0 }, { true, 30, 0, 0 }, {} };
    float distance = 0, height = 0;
    EXPECT(Nearest(places, 2, distance, height) == 1);
    EXPECT(distance == 20.0f && height == 0.0f);
    EXPECT(!TooFar(places, 2, Reach, Drop)); // the nearest one counts, not Player 1

    places[2].x = 40; // 30 from the nearest
    EXPECT(TooFar(places, 2, Reach, Drop));

    places[2] = { true, 10, 3, -16 }; // close across, 16 below
    EXPECT(Nearest(places, 2, distance, height) == 1);
    EXPECT(height == 16.0f);
    EXPECT(TooFar(places, 2, Reach, Drop));

    places[2].z = -14; // within the drop
    EXPECT(!TooFar(places, 2, Reach, Drop));

    // Player 4 far from everyone, but nobody else in play: no pull.
    Place alone[4] = { {}, {}, {}, { true, 100, 100, 100 } };
    EXPECT(Nearest(alone, 3, distance, height) == -1);
    EXPECT(!TooFar(alone, 3, Reach, Drop));
    // Not in play: never pulled.
    places[3] = { false, 500, 0, 0 };
    EXPECT(!TooFar(places, 3, Reach, Drop));

    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
