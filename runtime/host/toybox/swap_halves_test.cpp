// Checks Swap halves' rows and refusals (host/toybox/swap_halves.h), from the catalogue; no game data.
// usage: ArkeyanToyboxSwapHalvesTest
#include "host/toybox/swap_halves.h"
#include <cstdio>

namespace
{
    int g_checks = 0;
    int g_failures = 0;

#define CHECK(condition)                                                                                               \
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
    using namespace toybox::swaphalves;
    const std::vector<uint16_t> tops = Halves(0), bottoms = Halves(1);
    CHECK(tops.size() == 16 && bottoms.size() == 16);
    CHECK(tops.front() == 2000 && tops.back() == 2015 && bottoms.front() == 1000 && bottoms.back() == 1015);
    // Left and right spin through the 16, round both ends.
    CHECK(Spin(0, 2003, 1) == 2004 && Spin(0, 2003, -1) == 2002);
    CHECK(Spin(0, 2015, 1) == 2000 && Spin(0, 2000, -1) == 2015 && Spin(1, 1015, 1) == 1000);
    uint16_t type = 1005;
    for (int i = 0; i < 16; i++)
        type = Spin(1, type, 1);
    CHECK(type == 1005);
    CHECK(Spin(0, 14, 1) == tops[1]); // not a top: from the first
    // A swapper on a seat can't be swapped; another game's use comes first.
    CHECK(Check(false, true) == Refusal::OnSeat && Check(true, true) == Refusal::InUse);
    CHECK(Check(false, false, true) == Refusal::Starter && Check(false, false) == Refusal::None);
    // Original bottom: offered with a top whose own bottom is not the one picked.
    CHECK(OffersOriginalBottom(2003, 1005) && !OffersOriginalBottom(2003, 1003));
    CHECK(!OffersOriginalBottom(0, 1003) && !OffersOriginalBottom(1003, 1005));
    printf("swap halves test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
