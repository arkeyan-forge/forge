// [ssa] hud_edge's offsets (games/spyros-adventure/ssa/hud_edge.h): each panel toward its own corner, flush at 100. No game data:
// ./ArkeyanSsaHudEdgeTest
#include "hud_edge.h"
#include <cmath>
#include <cstdio>

using namespace ssahud;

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

    bool Near(float a, float b) { return std::fabs(a - b) < 0.01f; }
}

int main()
{
    // 0: every panel stays where the game puts it.
    for (uint32_t player = 0; player < 4; player++)
        EXPECT(EdgeOffset(player, 0).x == 0 && EdgeOffset(player, 0).y == 0);
    // 100: each panel's outer edges on its own corner's.
    EXPECT(Near(PanelLeft + EdgeOffset(0, 100).x, -FrameHalfWidth));
    EXPECT(Near(PanelBottom + EdgeOffset(0, 100).y, -FrameHalfHeight));
    EXPECT(Near(PanelRight + EdgeOffset(1, 100).x, FrameHalfWidth));
    EXPECT(Near(PanelBottom + EdgeOffset(1, 100).y, -FrameHalfHeight));
    EXPECT(Near(PanelLeft + EdgeOffset(2, 100).x, -FrameHalfWidth));
    EXPECT(Near(PanelTop + SpareRise + EdgeOffset(2, 100).y, FrameHalfHeight));
    EXPECT(Near(PanelRight + EdgeOffset(3, 100).x, FrameHalfWidth));
    EXPECT(Near(PanelTop + SpareRise + EdgeOffset(3, 100).y, FrameHalfHeight));
    // Toward its own corner: left panels left, bottom panels down; above 100 is 100; halfway is half.
    EXPECT(EdgeOffset(0, 50).x < 0 && EdgeOffset(0, 50).y < 0 && EdgeOffset(1, 50).x > 0 && EdgeOffset(1, 50).y < 0);
    EXPECT(EdgeOffset(2, 50).x < 0 && EdgeOffset(2, 50).y > 0 && EdgeOffset(3, 50).x > 0 && EdgeOffset(3, 50).y > 0);
    EXPECT(Near(EdgeOffset(3, 150).x, EdgeOffset(3, 100).x) && Near(EdgeOffset(3, 150).y, EdgeOffset(3, 100).y));
    EXPECT(Near(EdgeOffset(0, 50).x * 2, EdgeOffset(0, 100).x));
    // Players 3 and 4 keep their row: still above Players 1 and 2 at 100.
    EXPECT(PanelBottom + SpareRise + EdgeOffset(2, 100).y > PanelTop + EdgeOffset(0, 100).y);
    printf("ssa hud edge test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
