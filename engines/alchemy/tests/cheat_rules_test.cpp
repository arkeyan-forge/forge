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
    CHECK(alchemy::GodMode(true, true, false)); // a player's Skylander
    CHECK(alchemy::GodMode(true, false, true)); // their vehicle
    CHECK(!alchemy::GodMode(true, false, false)); // a minion: the game must be able to end it
    CHECK(!alchemy::GodMode(false, true, true));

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
    CHECK(Multiplied(Xp, 0, 30.0, Xp, Gold, 5, 5) == 150.0); // experience picked up
    CHECK(Multiplied(Gold, 0, 25.0, Xp, Gold, 2, 2) == 50.0); // a coin
    CHECK(Multiplied(Gold, 0, -250.0, Xp, Gold, 10, 10) == -250.0); // a purchase
    CHECK(Multiplied(Xp, 1, 900.0, Xp, Gold, 10, 10) == 900.0); // the figure's own XP loaded
    CHECK(Multiplied(9, 0, 3.0, Xp, Gold, 10, 10) == 3.0); // another stat
    CHECK(Multiplied(Xp, 0, 30.0, Xp, Gold, 1, 1) == 30.0); // off
    // XP x0: no gain of XP, gold at its own factor.
    CHECK(Multiplied(Xp, 0, 30.0, Xp, Gold, 0, 1) == 0.0);
    CHECK(Multiplied(Gold, 0, 25.0, Xp, Gold, 0, 1) == 25.0);
    CHECK(Multiplied(Gold, 0, 25.0, Xp, Gold, 0, 5) == 125.0);
    CHECK(Multiplied(Gold, 0, 25.0, Xp, Gold, 5, 0) == 0.0); // no gold, XP at its own factor
    CHECK(Multiplied(Xp, 0, 30.0, Xp, Gold, 5, 0) == 150.0);
    CHECK(Multiplied(Gold, 0, -250.0, Xp, Gold, 5, 0) == -250.0); // a purchase still costs
    CHECK(Multiplied(Xp, 1, 900.0, Xp, Gold, 0, 5) == 900.0); // the figure's own XP loaded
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

    // Giants and Trap Team: the award macros' script variables, in the order the scripts write them.
    using Awards = alchemy::ScriptAwards;
    using N = Awards::Name;
    constexpr uint32_t AmountRecord = 0xA1589EE8, Tally = 0xA22D8FA0;
    {
        Awards awards; // a coin of 3 at x5, the tally at 5: "amount" becomes 15, the tally 20
        CHECK(awards.Written(N::Amount, AmountRecord, 0, 3, 5, 5).value == 3); // bound
        CHECK(awards.Written(N::Amount, AmountRecord, 3, 3, 5, 5).value == 3); // rounded
        CHECK(awards.Written(N::Other, 0x100, 0, 7, 5, 5).value == 7);
        const Awards::Write tally = awards.Written(N::LootCollected, Tally, 5, 8, 5, 5);
        CHECK(tally.value == 20 && tally.amountRecord == AmountRecord && tally.amount == 15);
        CHECK(awards.Written(N::LootCollected, Tally, 20, 23, 5, 5).amountRecord == 0); // once per award
    }
    {
        Awards awards;
        awards.Written(N::Amount, AmountRecord, 0, 3, 5, 5);
        CHECK(awards.Written(N::LootCollected, Tally, 5, 9, 5, 5).amountRecord == 0); // not this award's gain
        awards.Written(N::Amount, AmountRecord, 0, 0, 5, 5);
        CHECK(awards.Written(N::LootCollected, Tally, 5, 5, 5, 5).amountRecord == 0); // nothing gained
        awards.Written(N::Amount, AmountRecord, 0, 4, 5, 5);
        for (int i = 0; i < 65; i++)
            awards.Written(N::Other, 0x100, 0, i, 5, 5);
        CHECK(awards.Written(N::LootCollected, Tally, 5, 9, 5, 5).amountRecord == 0); // too far from the award
    }
    {
        Awards awards; // an orb of 25 at x10: "amount" = exp value * amount
        awards.Written(N::Amount, 0xA0, 0, 25, 10, 10); // bound
        awards.Read(N::ExpValue);
        awards.Read(N::Amount);
        CHECK(awards.Written(N::Amount, 0xA0, 25, 25, 10, 10).value == 250);
        CHECK(awards.Written(N::Amount, 0xA0, 250, 250, 10, 10).value == 250); // the next write is not multiplied
        awards.Read(N::ExpValue); // an enemy's XP checked at its death, then other writes
        awards.Written(N::Other, 0x100, 0, 1, 10, 10);
        CHECK(awards.Written(N::Amount, 0xA0, 0, 25, 10, 10).value == 25);
        awards.Read(N::ExpValue);
        CHECK(awards.Written(N::Amount, 0xA0, 25, 25, 1, 1).value == 25); // off
        awards.Read(N::ExpValue);
        CHECK(awards.Written(N::Amount, 0xA0, 0x7FFFFFF0, 0x7FFFFFF0, 10, 10).value == 0x7FFFFFFF);
    }
    for (const uint32_t gold : { 0u, 1u, 5u }) // XP x0: an orb gives nothing, the coin after it its gold
    {
        Awards awards;
        awards.Written(N::Amount, 0xA0, 0, 25, 0, gold);
        awards.Read(N::ExpValue);
        CHECK(awards.Written(N::Amount, 0xA0, 25, 25, 0, gold).value == 0);
        CHECK(awards.Written(N::LootCollected, Tally, 5, 5, 0, gold).amountRecord == 0);
        CHECK(awards.Written(N::Amount, AmountRecord, 0, 3, 0, gold).value == 3);
        const Awards::Write tally = awards.Written(N::LootCollected, Tally, 5, 8, 0, gold);
        CHECK(tally.amount == int32_t(3 * gold) && tally.value == int32_t(5 + 3 * gold));
    }
    printf("%d failures\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
