// ArkeyanPlayerPanelsTest: the extra players' panels (host/player_panels.h).
#include "host/player_panels.h"
#include <cstdio>

int main()
{
    int failures = 0;
    const auto check = [&](bool ok, const char* what) {
        if (!ok)
        {
            std::printf("FAIL: %s\n", what);
            failures++;
        }
    };
    using namespace playerpanels;
    check(!Shown(), "nothing shown at first");
    Set(1, { State::Join, {}, 0, 0 });
    check(Shown() && Get(1).state == State::Join && Get(0).state == State::Hidden, "Player 4's join prompt");
    Set(0, { State::Playing, "Eruptor", 150, 300 });
    check(Get(0).name == "Eruptor" && HealthShare(Get(0)) == 0.5f, "Player 3 playing, half health");
    Set(2, { State::Playing, "x", 1, 1 });
    Set(-1, { State::Playing, "x", 1, 1 });
    check(Get(2).state == State::Hidden && Get(-1).state == State::Hidden, "out of range ignored");
    check(HealthShare({ State::Playing, "a", 400, 300 }) == 1 && HealthShare({ State::Playing, "a", 5, 0 }) == 0,
        "health share clamped");
    Set(0, {});
    Set(1, {});
    check(!Shown(), "all hidden again");
    check(Colour(0) != Colour(1), "a colour each");
    if (failures == 0)
        std::printf("ArkeyanPlayerPanelsTest: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
