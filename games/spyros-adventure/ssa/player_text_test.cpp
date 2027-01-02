// Players 3 and 4's portal prompt (games/spyros-adventure/ssa/player_text.h): the number changed in plain and full-width digits, the
// markup and $NAME$ references left alone, a 2 inside a longer number skipped, a line without one. Made-up lines, no
// game text: ./ArkeyanSsaPlayerTextTest
#include "player_text.h"
#include <cstdio>

using namespace ssaplayers;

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
    EXPECT(PromptPlayer(Player3Prompt) == 3);
    EXPECT(PromptPlayer(Player4Prompt) == 4);
    EXPECT(PromptPlayer(Player2Prompt) == 0);
    EXPECT(PromptStandIn() == 0);
    SetPromptStandIn(4);
    EXPECT(PromptStandIn() == 4);
    SetPromptStandIn(0);

    EXPECT(WithPlayerNumber("Hero 2, go!", 3) == "Hero 3, go!");
    EXPECT(WithPlayerNumber("Hero 2, go!", 4) == "Hero 4, go!");
    // The markup's own digits stay: an icon, a colour, a literal ampersand, a $NAME$ reference.
    EXPECT(WithPlayerNumber("&ICON(0,ICON_A2) Hero 2", 3) == "&ICON(0,ICON_A2) Hero 3");
    EXPECT(WithPlayerNumber("&COLOR(255,2,2)&&2 &RESTORE_COLOR", 4) == "&COLOR(255,2,2)&&4 &RESTORE_COLOR");
    EXPECT(WithPlayerNumber("$HERO2$ go", 3).empty());
    // A 2 inside a longer number is not the player's.
    EXPECT(WithPlayerNumber("Level 12, hero 2", 3) == "Level 12, hero 3");
    EXPECT(WithPlayerNumber("x 25 y", 3).empty());
    // Full-width digits (U+FF12 -> U+FF13), and one next to another full-width digit.
    EXPECT(WithPlayerNumber("\xE3\x83\x92\xEF\xBC\x92", 3) == "\xE3\x83\x92\xEF\xBC\x93");
    EXPECT(WithPlayerNumber("\xEF\xBC\x91\xEF\xBC\x92", 4).empty());
    EXPECT(WithPlayerNumber("no number here", 3).empty());
    EXPECT(WithPlayerNumber("", 3).empty());
    EXPECT(OwnLine(4).find('4') != std::string::npos);

    fprintf(stderr, "%d checks, %d failed\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
