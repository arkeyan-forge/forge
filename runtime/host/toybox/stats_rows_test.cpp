// The Skylander Stats screen's row order (host/toybox/stats_rows.h): no font, window or game needed.
#include "host/toybox/stats_rows.h"
#include <cstdio>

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
}

int main()
{
    using namespace toybox::stats_rows;

    // A figure that is not a swapper: the upgrades, then Cancel; no bottom row.
    CHECK(Step(Upgrades, 1, false) == Cancel);
    CHECK(Step(Cancel, -1, false) == Upgrades);
    CHECK(Step(Save, 1, false) == Nickname);
    CHECK(Step(Nickname, -1, false) == Save);
    CHECK(Step(BottomUpgrades, 1, false) == Nickname);
    CHECK(Order(false).size() == 11);

    // A swapper: the bottom's upgrades come after the top's, before Cancel, both ways.
    CHECK(Step(Upgrades, 1, true) == BottomUpgrades);
    CHECK(Step(BottomUpgrades, 1, true) == Cancel);
    CHECK(Step(Cancel, -1, true) == BottomUpgrades);
    CHECK(Step(BottomUpgrades, -1, true) == Upgrades);
    CHECK(Step(Save, 1, true) == Nickname);
    CHECK(Order(true).size() == 12);

    // Every row once, whichever way round.
    for (bool swapper : { false, true })
    {
        int row = Nickname, seen = 0;
        do
        {
            row = Step(row, 1, swapper);
            seen++;
        } while (row != Nickname && seen < 20);
        CHECK(seen == int(Order(swapper).size()));
    }

    printf("%d checks, %d failures\n", g_checks, g_failures);
    puts(g_failures ? "FAIL: stats rows" : "PASS: stats rows: a swapper's bottom upgrades row, order both ways");
    return g_failures ? 1 : 0;
}
