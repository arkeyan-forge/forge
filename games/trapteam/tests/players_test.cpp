// Players 3 and 4's rules (extra_players.h): no disc, translated code or window.
#include "extra_players.h"
#include <cmath>
#include <cstdio>

namespace
{
    int failures = 0;
    void Check(bool condition, const char* text)
    {
        if (!condition)
        {
            fprintf(stderr, "FAIL: %s\n", text);
            ++failures;
        }
    }
}

int main()
{
    using namespace trapteam;
    Check(PlayerRecords(2, 0, true, true) == 4, "the start-up script's two records become four");
    Check(PlayerRecords(2, 0, true, false) == 2, "two records with Players 3 and 4 off");
    Check(PlayerRecords(2, 2, true, true) == 2, "a list already made is left alone");
    Check(PlayerRecords(2, 0, false, true) == 2, "another list of two is left alone");
    Check(PlayerRecords(3, 0, true, true) == 3, "another count is left alone");
    Check(CharacterCap(2) == 4, "the story's two characters become four");
    Check(CharacterCap(1) == 1 && CharacterCap(4) == 4, "other caps are left alone");
    Check(RaisedPanel(96.f) == 96.f + PanelRaise && PanelRaise > 0, "Players 3 and 4's panels go up");
    const Spot p1{ 0, 10, 0 };
    bool warped = false;
    Spot to = Leash(p1, Spot{ 50, 10, 0 }, nullptr, warped);
    Check(!warped && to.x == 50, "a character near Player 1 stays where it is");
    const Spot was{ 79, 10, 0 };
    to = Leash(p1, Spot{ 85, 10, 0 }, &was, warped);
    Check(!warped && to.x == 79, "past the stop, a move away is undone");
    const Spot further{ 90, 10, 0 };
    to = Leash(p1, Spot{ 85, 10, 0 }, &further, warped);
    Check(!warped && to.x == 85, "past the stop, a move back is kept");
    to = Leash(p1, Spot{ 200, 10, 0 }, nullptr, warped);
    Check(warped && std::fabs(to.x - LeashLanding) < 0.01f && to.y == 12, "left too far: back by Player 1");
    to = Leash(p1, Spot{ 0, 10 + LeashWarpHeight + 1, 0 }, nullptr, warped);
    Check(warped && to.y == 12, "too far up or down: back by Player 1");
    if (failures == 0)
        printf("players: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
