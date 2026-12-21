// SFPlayersTest: the rules of Players 3 and 4 in Swap Force (extra_players.h).
#include "extra_players.h"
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
    Check(FreeExtra(false, false) == 0 && FreeExtra(true, false) == 1 && FreeExtra(false, true) == 0, "free extra");
    Check(FreeExtra(true, true) == -1, "both extra players play");

    if (g_failures == 0)
        std::printf("SFPlayersTest: all checks passed\n");
    return g_failures == 0 ? 0 : 1;
}
