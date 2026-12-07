// The seats of the real portal's toys (host/toybox/real_seats.h): no files, device, window or game needed.
#include "host/toybox/real_seats.h"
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

    // Two player seats, then a magic item seat taking only untyped tags (`Half::None` here).
    std::vector<toybox::realseats::Placed> Seat(const std::vector<toybox::realseats::Tag>& tags)
    {
        return toybox::realseats::Seat(tags, 3,
            [&](size_t seat, size_t tag) { return seat < 2 || tags[tag].half == toybox::realseats::Half::None; });
    }
}

int main()
{
    using namespace toybox::realseats;

    // A swapper, its bottom read in the lower slot: one seat, the top first; Player 2 stays free.
    auto placed = Seat({ { 0, Half::Bottom }, { 1, Half::Top } });
    CHECK(placed[0].slot == 1 && placed[0].slot2 == 0);
    CHECK(placed[1].slot == -1 && placed[1].slot2 == -1);

    // Top first: the same.
    placed = Seat({ { 2, Half::Top }, { 3, Half::Bottom } });
    CHECK(placed[0].slot == 2 && placed[0].slot2 == 3 && placed[1].slot == -1);

    // Two swappers: one each.
    placed = Seat({ { 0, Half::Top }, { 1, Half::Bottom }, { 2, Half::Bottom }, { 3, Half::Top } });
    CHECK(placed[0].slot == 0 && placed[0].slot2 == 1);
    CHECK(placed[1].slot == 3 && placed[1].slot2 == 2);

    // Two tops: a seat each, never one seat.
    placed = Seat({ { 0, Half::Top }, { 1, Half::Top } });
    CHECK(placed[0].slot == 0 && placed[0].slot2 == -1 && placed[1].slot == 1 && placed[1].slot2 == -1);

    // A swapper beside another figure: the figure keeps its own seat.
    placed = Seat({ { 0, Half::None }, { 1, Half::Top }, { 2, Half::Bottom } });
    CHECK(placed[0].slot == 0 && placed[0].slot2 == -1);
    CHECK(placed[1].slot == 1 && placed[1].slot2 == 2);

    // A seat that does not fit is skipped; a third half waits on a seat of its own.
    placed = Seat({ { 0, Half::Top }, { 1, Half::Bottom }, { 2, Half::Top } });
    CHECK(placed[0].slot == 0 && placed[0].slot2 == 1 && placed[1].slot == 2 && placed[1].slot2 == -1);

    // No seat for it: left off.
    placed = Seat({ { 0, Half::Top }, { 1, Half::Top }, { 2, Half::Top } });
    CHECK(placed[2].slot == -1);

    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
