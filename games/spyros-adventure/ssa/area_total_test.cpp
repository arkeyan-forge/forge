// The area total of Dragon's Peak's record (games/spyros-adventure/ssa/area_total.h): corrected only for that level, and only when it is
// the disc's wrong one. No game data: ./ArkeyanSsaAreaTotalTest
#include "area_total.h"
#include <cstdio>

using namespace ssaprogress;

namespace
{
    int g_checks = 0, g_failures = 0;
#define EXPECT(condition)                                                                                              \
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
    constexpr uint32_t DarklightCrypt = 0x4133A11B, ShatteredIsland = 0x2F2FA0CC;
    EXPECT(AreaTotal(DragonsPeak, 8) == 6);
    // Already right, or a total another disc may hold.
    EXPECT(AreaTotal(DragonsPeak, 6) == 6);
    EXPECT(AreaTotal(DragonsPeak, 7) == 7);
    EXPECT(AreaTotal(DragonsPeak, 0) == 0);
    // Darklight Crypt's record is one area short: left as it is.
    EXPECT(AreaTotal(DarklightCrypt, 7) == 7);
    EXPECT(AreaTotal(ShatteredIsland, 8) == 8);
    EXPECT(AreaTotal(0, 8) == 8);

    printf("%s: %d checks, %d failure(s)\n", g_failures == 0 ? "PASS" : "FAIL", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
