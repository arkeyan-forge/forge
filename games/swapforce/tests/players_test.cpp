// SFPlayersTest: the rules of Players 3 and 4 in Swap Force (extra_players.h).
#include "extra_players.h"
#include <cmath>
#include <cstdio>

namespace
{
    int g_failures = 0;
    void Check(bool ok, const char* what)
    {
        if (!ok)
        {
            std::fprintf(stderr, "FAIL: %s\n", what);
            g_failures++;
        }
    }
}

bool sfplayers::FourPlayers() { return true; }

int main()
{
    using namespace sfplayers;
    static_assert(SpareOwner(0x21) == 0 && SpareOwner(0x26) == 0 && SpareOwner(0x27) == 1 && SpareOwner(0x1F) == 1);
    static_assert(SpareOwner(0x44) == -1 && SpareOwner(0x28) == -1 && SpareOwner(0) == -1);
    static_assert(SlotIdOf(0x24) == 0x47 && SlotIdOf(0x2E) == 0x46 && SlotIdOf(0x44) == 0x44);
    static_assert(SpareOf(0, 0x44) == 0x21 && SpareOf(1, 0x3B) == 0x1F && SpareOf(1, 0x50) == 0x50);
    for (int e = 0; e < 2; e++)
        for (uint32_t id : SlotIds)
            Check(SlotIdOf(SpareOf(e, id)) == id && SpareOwner(SpareOf(e, id)) == e, "spare ids round trip");

    Check(SpareKey("71:actors\\legs_aviator.igz", 0) == "36:actors\\legs_aviator.igz", "half key, Player 3");
    Check(SpareKey("68:models\\x", 1) == "39:models\\x", "hero key, Player 4");
    Check(SpareKey("77:models\\x", 0).empty(), "not a slot id");
    Check(SpareKey("models\\x", 0).empty() && SpareKey(":x", 0).empty() && SpareKey("7a:x", 0).empty(), "no id");
    for (int e = 0; e < 2; e++)
        for (uint32_t id : SlotIds)
        {
            const std::string key = std::to_string(id) + ":a";
            Check(SpareKey(key, e).size() == key.size(), "a spare key fits where the key was");
        }

    Check(MayJoin(2, 0, 1, -1, -1), "third controller with Players 1 and 2 playing");
    Check(!MayJoin(2, 0, -1, -1, -1), "Player 2's seat free: the game takes it");
    Check(!MayJoin(1, 0, 1, -1, -1), "Player 2's controller");
    Check(!MayJoin(3, 0, 1, 3, -1), "Player 3's controller");
    Check(MayJoin(3, 0, 1, 2, -1), "fourth controller with Player 3 playing");
    Check(ModeTakesFour(ModeStory), "Story mode takes four");
    Check(!ModeTakesFour(8) && !ModeTakesFour(1024) && !ModeTakesFour(2048) && !ModeTakesFour(0),
        "Battle Mode, Swap Zones, lock puzzles and no mode stay two");
    Check(!Settled(10.5, 10.0) && Settled(11.0, 10.0),
        "a figure is claimed once its tags settle (a swapper's second half)");
    Check(FreeExtra(false, false) == 0 && FreeExtra(true, false) == 1 && FreeExtra(false, true) == 0, "free extra");
    Check(FreeExtra(true, true) == -1, "both extra players play");

    bool warped = false;
    const Spot p1{ 100, 200, 50 };
    Spot at = Leash(p1, { 300, 200, 50 }, nullptr, warped);
    Check(!warped && at.x == 300, "within the stop: left alone");
    const Spot last{ 100 + LeashStop - 10, 200, 50 };
    at = Leash(p1, { 100 + LeashStop + 30, 200, 60 }, &last, warped);
    Check(!warped && at.x == last.x && at.z == 60, "walking past the stop: held at its last place");
    const Spot farLast{ 100 + LeashStop + 50, 200, 50 };
    at = Leash(p1, { 100 + LeashStop + 20, 200, 50 }, &farLast, warped);
    Check(!warped && at.x == 100 + LeashStop + 20, "Player 1 walked away: free to come back");
    at = Leash(p1, { 100 + LeashWarp + 100, 200, 50 }, &last, warped);
    Check(warped && std::fabs(at.x - (100 + LeashLanding)) < 0.01f && at.y == 200, "too far: put by Player 1");
    at = Leash(p1, { 120, 200, 50 - LeashWarpHeight - 1 }, &last, warped);
    Check(warped && at.z > p1.z, "fell below: put by Player 1");
    at = Behind(p1, 1.5707964f);
    Check(
        std::fabs(at.x - p1.x) < 0.01f && std::fabs(at.y - (p1.y - LeashLanding)) < 0.01f && at.z == p1.z + ArrivalRise,
        "arrives behind Player 1, above the floor");
    Check(InFrame(p1, { p1.x + LeashWarp - 1, p1.y, p1.z }) && !InFrame(p1, { p1.x + LeashWarp + 1, p1.y, p1.z }) &&
              !InFrame(p1, { p1.x, p1.y, p1.z - LeashWarpHeight - 1 }),
        "the camera counts a hero where the leash leaves it");
    Check(!FellThrough(564, 564) && !FellThrough(564, 564 - FallThroughDepth + 10) && FellThrough(564, 64),
        "landed on the floor, or fell through to the hold");

    {
        std::vector<uint32_t> blue(16 * 16, 0xFFD6BA62u), red(16 * 16, 0xFF000078u), grey(16 * 16, 0xFF808080u);
        Check(RepaintRing(blue, 16, 16) && blue[0] == 0xFF35D62Au && blue[255] == blue[0], "Player 1's ring: green");
        Check(RepaintRing(red, 16, 16) && red[0] == 0xFF00A8C0u, "Player 2's ring: yellow");
        Check(!RepaintRing(grey, 16, 16), "a grey picture is left");
        std::vector<uint32_t> big(32 * 32, 0xFFD6BA62u), mixed(16 * 16, 0xFFD6BA62u);
        mixed[7] = 0xFFFFFFFFu;
        Check(!RepaintRing(big, 32, 32) && !RepaintRing(mixed, 16, 16), "only small pictures of one colour");
    }
    if (g_failures == 0)
        std::printf("SFPlayersTest: all checks passed\n");
    return g_failures == 0 ? 0 : 1;
}
