// Checks which stat changes "Infinite gold" zeroes and fills to the cap, which the XP and gold multiplier
// multiplies, and which Skylander Revive calls out of health (engines/alchemy/cheat_rules.h). No game data.
// usage: ArkeyanCheatRulesTest
#include "cheat_rules.h"
#include <cstdio>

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
}

int main()
{
    using alchemy::FillGold;
    using alchemy::KeepGold;
    constexpr uint32_t Gold = 13;
    CHECK(KeepGold(Gold, 0, -250.0, Gold)); // a purchase
    CHECK(!KeepGold(Gold, 0, 25.0, Gold)); // a coin picked up
    CHECK(!KeepGold(Gold, 0, 0.0, Gold));
    CHECK(!KeepGold(Gold, 1, 0.0, Gold)); // the figure's own gold loaded
    CHECK(!KeepGold(11, 0, -1.0, Gold)); // another stat
    CHECK(!KeepGold(Gold, 3, -5.0, Gold)); // a clamp
    CHECK(FillGold(Gold, Gold)); // any change of the gold stat, whatever its mode
    CHECK(!FillGold(11, Gold)); // another stat
    // The XP and gold multiplier: a gain of XP (11) or gold, nothing else.
    using alchemy::Multiplied;
    constexpr uint32_t Xp = 11;
    CHECK(Multiplied(Xp, 0, 30.0, Xp, Gold, 5) == 150.0); // experience picked up
    CHECK(Multiplied(Gold, 0, 25.0, Xp, Gold, 2) == 50.0); // a coin
    CHECK(Multiplied(Gold, 0, -250.0, Xp, Gold, 10) == -250.0); // a purchase
    CHECK(Multiplied(Xp, 1, 900.0, Xp, Gold, 10) == 900.0); // the figure's own XP loaded
    CHECK(Multiplied(9, 0, 3.0, Xp, Gold, 10) == 3.0); // another stat
    CHECK(Multiplied(Xp, 0, 30.0, Xp, Gold, 1) == 30.0); // off
    // Revive: what the portal's Load step calls out of health.
    using alchemy::OutOfHealth;
    CHECK(OutOfHealth(false, 0)); // Swap Force: no health, not kept alive
    CHECK(OutOfHealth(false, -12));
    CHECK(!OutOfHealth(false, 1));
    CHECK(!OutOfHealth(true, 0)); // the game keeps it alive
    CHECK(OutOfHealth(0.0f)); // SuperChargers, Imaginators: the health fraction
    CHECK(OutOfHealth(-0.0f));
    CHECK(OutOfHealth(4e-7f));
    CHECK(!OutOfHealth(0.01f));
    CHECK(!OutOfHealth(1.0f));
    printf("%d failures\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
