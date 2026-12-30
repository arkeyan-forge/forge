// Checks which collectible tracker a toy marks (engines/alchemy/toy_trackers.h): the variant decoded as the game does,
// the exact variant before the plain tracker, swapper halves under both types. No game data. usage: ArkeyanToyTrackersTest
#include "toy_trackers.h"
#include <cstdio>
#include <vector>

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

    alchemy::Tracker Make(uint32_t toy, int32_t deco, int32_t year, uint8_t a = 0, uint8_t b = 0, uint8_t c = 0)
    {
        alchemy::Tracker t;
        t.toyType = toy;
        t.variant.deco = deco;
        t.variant.year = year;
        t.variant.flags[0] = a;
        t.variant.flags[1] = b;
        t.variant.flags[2] = c;
        return t;
    }
}

int main()
{
    using alchemy::PickTracker;

    // The variant word: deco low byte, flags in bits 9-11, year in the top nibble; bit 8 is ignored.
    const alchemy::TrackerVariant v = alchemy::ToyVariant(0x5E15);
    CHECK(v.deco == 0x15 && v.year == 5 && v.flags[0] == 1 && v.flags[1] == 1 && v.flags[2] == 1);
    CHECK(alchemy::ToyVariant(0x0100).deco == 0 && alchemy::ToyVariant(0x0100).flags[0] == 0);

    // A toy with a plain tracker and a deco: variant 0 takes the plain one, the deco's variant its own.
    const std::vector<alchemy::Tracker> fiesta = { Make(3400, 0x15, -1, 1), Make(3400, -1, 4), Make(3401, -1, 4) };
    CHECK(PickTracker(fiesta, 3400, 0, 4) == 1);
    CHECK(PickTracker(fiesta, 3400, 0x0215, 4) == 0);
    CHECK(PickTracker(fiesta, 3401, 0, 4) == 2);
    // A deco the game does not tell apart falls back to the plain tracker; a year must match unless the tracker takes any.
    CHECK(PickTracker(fiesta, 3400, 0x0216, 4) == 1);
    const std::vector<alchemy::Tracker> dated = { Make(7, 3, 2), Make(7, -1, 4) };
    CHECK(PickTracker(dated, 7, 0x2003, 4) == 0);
    CHECK(PickTracker(dated, 7, 0x3003, 4) == 1);

    // No tracker for the toy (a toy the game does not collect): none.
    CHECK(PickTracker(fiesta, 9999, 0, 4) == -1);
    CHECK(PickTracker({}, 3400, 0, 4) == -1);

    // A swapper half under its other type.
    const std::vector<alchemy::Tracker> swapper = { Make(2003, -1, 4) };
    CHECK(PickTracker(swapper, 1003, 0, 4) == 0);
    CHECK(PickTracker(std::vector<alchemy::Tracker>{ Make(1003, -1, 4) }, 2003, 0, 4) == 0);
    CHECK(PickTracker(swapper, 1016, 0, 4) == -1);
    // Both halves tracked (Swap Force): each takes its own.
    const std::vector<alchemy::Tracker> halves = { Make(2003, 0, 2), Make(1003, 0, 2) };
    CHECK(PickTracker(halves, 1003, 0x2000, alchemy::NoPlainTracker) == 1);
    CHECK(PickTracker(halves, 2003, 0x2000, alchemy::NoPlainTracker) == 0);

    // Imaginators' plain tracker is of year 5.
    const std::vector<alchemy::Tracker> imaginators = { Make(3400, 0x15, -1, 1), Make(3400, -1, 5) };
    CHECK(PickTracker(imaginators, 3400, 0x0216, 5) == 1);
    CHECK(PickTracker(imaginators, 3400, 0x0216, 4) == -1);

    // Swap Force: no plain fallback, and an item's tracker with no variant takes every variant.
    CHECK(PickTracker(fiesta, 3400, 0x0216, alchemy::NoPlainTracker) == -1);
    CHECK(PickTracker(fiesta, 3400, 0x0215, alchemy::NoPlainTracker) == 0);
    alchemy::Tracker item = Make(201, 0, 0);
    item.anyVariant = true;
    CHECK(PickTracker(std::vector<alchemy::Tracker>{ item }, 201, 0x0002, alchemy::NoPlainTracker) == 0);
    // Seen in a Swap Force run: Series 2 Eruptor (0x1801) marks the tracker of deco 1, year 1, the third flag.
    const std::vector<alchemy::Tracker> eruptor = { Make(9, 0, 0), Make(9, 6, 1, 1), Make(9, 1, 1, 0, 0, 1),
        Make(9, 2, 2, 0, 1, 1), Make(9, -1, 2) };
    CHECK(PickTracker(eruptor, 9, 0x1801, alchemy::NoPlainTracker) == 2);
    CHECK(PickTracker(eruptor, 9, 0, alchemy::NoPlainTracker) == 0);
    CHECK(alchemy::CombinationBit(2004, 1000) == 64);
    CHECK(alchemy::CombinationBit(2003, 1004) == 52);
    CHECK(alchemy::CombinationBit(2015, 1015) == 255);
    CHECK(alchemy::CombinationBit(1000, 2004) == -1);
    CHECK(alchemy::CombinationBit(2016, 1000) == -1);

    if (g_failures == 0)
        printf("PASS: ArkeyanToyTrackersTest\n");
    return g_failures == 0 ? 0 : 1;
}
