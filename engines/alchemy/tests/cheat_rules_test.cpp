// Checks which stat changes "Infinite gold" zeroes and which it fills to the cap (engines/alchemy/cheat_rules.h). No game data.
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
    printf("%d failures\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
