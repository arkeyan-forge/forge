// Checks the test-only level end of the Lux engine (games/spyros-adventure/lux/level_complete.h): which of the loaded level triggers
// fires, when, and never one of another level, a stale one or one that leads back into the same level. No game data.
// usage: ArkeyanLevelCompleteTest
#include "level_complete.h"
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

    constexpr uint32_t Hub = 0xD1F4E59D, Level27 = 0x2F2FA0CC, Level18 = 0x11111118, Level10 = 0x1010,
                       Kaos = 0xAE44665C;
    const lux::LevelComplete::Free Ready{ true };
}

int main()
{
    using lux::LevelComplete;

    // Off: nothing fires.
    {
        LevelComplete end(0.0);
        end.Loaded(0x40001000, Hub, true, Level27, Level27);
        CHECK(end.Frame(Level27, 0.0, Ready).trigger == 0);
        CHECK(end.Frame(Level27, 1000.0, Ready).trigger == 0);
    }

    // The hub's trigger leads nowhere (next 0): it never fires.
    {
        LevelComplete end(1.0);
        end.Loaded(0x40001630, 0, true, Hub, Hub);
        CHECK(end.Frame(Hub, 0.0, Ready).trigger == 0);
        CHECK(end.Frame(Hub, 10.0, Ready).trigger == 0);
    }

    // The level's completing trigger fires once, `delay` seconds after the level's first frame.
    {
        LevelComplete end(30.0);
        end.Loaded(0x40001000, Hub, true, Level27, Level27);
        CHECK(end.Frame(Level27, 100.0, Ready).trigger == 0);
        CHECK(end.Frame(Level27, 129.9, Ready).trigger == 0);
        CHECK(end.Frame(Level27, 130.0, Ready).trigger == 0x40001000);
        CHECK(end.Frame(Level27, 131.0, Ready).trigger == 0);
        CHECK(end.Frame(Level27, 500.0, Ready).trigger == 0);
    }

    // Not while the game is paused or the hero's controls are locked (a cinematic): it waits for them to free.
    {
        LevelComplete end(10.0);
        end.Loaded(0x40001000, Hub, true, Level27, Level27);
        CHECK(end.Frame(Level27, 0.0, Ready).trigger == 0);
        CHECK(end.Frame(Level27, 20.0, LevelComplete::Free{ false }).trigger == 0);
        CHECK(end.Frame(Level27, 21.0, Ready).trigger == 0x40001000);
    }

    // A trigger that does not complete its level, or leads back into it (level_018 has one), never fires.
    {
        LevelComplete end(5.0);
        end.Loaded(0x40002000, Level18, true, Level18, Level18);
        end.Loaded(0x40002100, Hub, false, Level18, Level18);
        CHECK(end.Frame(Level18, 0.0, Ready).trigger == 0);
        CHECK(end.Frame(Level18, 50.0, Ready).trigger == 0);
        end.Loaded(0x40002200, Hub, true, Level18, Level18);
        CHECK(end.Frame(Level18, 51.0, Ready).trigger == 0x40002200);
    }

    // The hub has no trigger of its own: the level's left from before never fires there (it leads to the hub), nor in
    // a level loaded later.
    {
        LevelComplete end(5.0);
        end.Loaded(0x40001000, Hub, true, Level27, Level27);
        CHECK(end.Frame(Level27, 0.0, Ready).trigger == 0);
        CHECK(end.Frame(Level27, 10.0, Ready).trigger == 0x40001000);
        CHECK(end.Frame(Hub, 20.0, Ready).trigger == 0);
        CHECK(end.Frame(Hub, 100.0, Ready).trigger == 0);
        CHECK(end.Frame(Level10, 110.0, Ready).trigger == 0);
        CHECK(end.Frame(Level10, 200.0, Ready).trigger == 0);
    }

    // Triggers loaded while the level manager still names the level left (current) count by the level asked for.
    {
        LevelComplete end(5.0);
        end.Loaded(0x40003000, Kaos, true, Hub, Level10);
        CHECK(end.Frame(Level10, 0.0, Ready).trigger == 0);
        CHECK(end.Frame(Level10, 5.0, Ready).trigger == 0x40003000);
        // Kaos' arena, then back in the hub: the old trigger leads to the arena, the arena's own to the hub.
        end.Loaded(0x40003100, Hub, true, Level10, Kaos);
        CHECK(end.Frame(Kaos, 6.0, Ready).trigger == 0);
        CHECK(end.Frame(Kaos, 11.0, Ready).trigger == 0x40003100);
        CHECK(end.Frame(Hub, 12.0, Ready).trigger == 0);
        CHECK(end.Frame(Hub, 30.0, Ready).trigger == 0);
    }

    // No level asked for any more when the trigger loads: the level manager's current one counts.
    {
        LevelComplete end(5.0);
        end.Loaded(0x40004000, Hub, true, Level27, 0);
        CHECK(end.Frame(Level27, 0.0, Ready).trigger == 0);
        CHECK(end.Frame(Level27, 5.0, Ready).trigger == 0x40004000);
    }

    // A level played again (a retry, or the hub and back) fires its newest trigger, once per visit.
    {
        LevelComplete end(5.0);
        end.Loaded(0x40001000, Hub, true, Level27, Level27);
        CHECK(end.Frame(Level27, 0.0, Ready).trigger == 0);
        CHECK(end.Frame(Level27, 5.0, Ready).trigger == 0x40001000);
        CHECK(end.Frame(Hub, 6.0, Ready).trigger == 0);
        end.Loaded(0x40005000, Hub, true, Hub, Level27);
        CHECK(end.Frame(Level27, 10.0, Ready).trigger == 0);
        CHECK(end.Frame(Level27, 15.0, Ready).trigger == 0x40005000);
        CHECK(end.Frame(Level27, 16.0, Ready).trigger == 0);
    }

    // The list keeps the newest triggers only.
    {
        LevelComplete end(1.0);
        for (uint32_t i = 0; i < LevelComplete::Kept + 10; i++)
            end.Loaded(0x50000000 + i * 0x100, Hub, true, Level10, Level10);
        CHECK(end.Frame(Level10, 0.0, Ready).trigger == 0);
        CHECK(end.Frame(Level10, 1.0, Ready).trigger == 0x50000000 + (LevelComplete::Kept + 9) * 0x100);
    }

    // The chain: in the hub, the first chapter, then after each chapter's end the next one; never past the last, and
    // the Kaos arena's end (not a chapter) leads nowhere.
    {
        constexpr uint32_t Level21 = 0x21212121, Arena = 0xA4A4A4A4;
        LevelComplete end(5.0);
        end.Chain({ Hub, Level27, Level21, Level10 });
        CHECK(end.Frame(Hub, 0.0, Ready).level == 0);
        CHECK(end.Frame(Hub, 5.0, LevelComplete::Free{ false }).level == 0);
        CHECK(end.Frame(Hub, 6.0, Ready).level == Level27);
        CHECK(end.Frame(Hub, 7.0, Ready).level == 0);
        end.Loaded(0x40001000, Hub, true, Level27, Level27);
        CHECK(end.Frame(Level27, 8.0, Ready).trigger == 0);
        CHECK(end.Frame(Level27, 13.0, Ready).trigger == 0x40001000);
        CHECK(end.Frame(Hub, 14.0, Ready).level == 0);
        CHECK(end.Frame(Hub, 19.0, Ready).level == Level21);
        end.Loaded(0x40002000, Hub, true, Level21, Level21);
        CHECK(end.Frame(Level21, 20.0, Ready).trigger == 0);
        CHECK(end.Frame(Level21, 25.0, Ready).trigger == 0x40002000);
        CHECK(end.Frame(Hub, 26.0, Ready).level == 0);
        CHECK(end.Frame(Hub, 31.0, Ready).level == Level10);
        end.Loaded(0x40003000, Arena, true, Level10, Level10);
        CHECK(end.Frame(Level10, 32.0, Ready).trigger == 0);
        CHECK(end.Frame(Level10, 37.0, Ready).trigger == 0x40003000);
        end.Loaded(0x40004000, Hub, true, Level10, Arena);
        CHECK(end.Frame(Arena, 38.0, Ready).trigger == 0);
        CHECK(end.Frame(Arena, 43.0, Ready).trigger == 0x40004000);
        CHECK(end.Frame(Hub, 44.0, Ready).level == 0);
        CHECK(end.Frame(Hub, 60.0, Ready).level == 0);
    }

    // The hub's own wait: a Heroic Challenge plays its timer out (the delay) after a short hub.
    {
        constexpr uint32_t Challenge = 0x056EFD66, FrontEnd = 0x0D2A3A2A;
        LevelComplete end(150.0);
        end.Chain({ Hub, Challenge }, 20.0);
        CHECK(end.Frame(Hub, 0.0, Ready).level == 0);
        CHECK(end.Frame(Hub, 19.0, Ready).level == 0);
        CHECK(end.Frame(Hub, 20.0, Ready).level == Challenge);
        end.Loaded(0x40006000, FrontEnd, true, Hub, Challenge);
        CHECK(end.Frame(Challenge, 25.0, Ready).trigger == 0);
        CHECK(end.Frame(Challenge, 170.0, Ready).trigger == 0);
        CHECK(end.Frame(Challenge, 175.0, Ready).trigger == 0x40006000);
        CHECK(end.Frame(Hub, 180.0, Ready).level == 0);
        CHECK(end.Frame(Hub, 300.0, Ready).level == 0);
    }

    // A Heroic Challenge has two exits to the front end: won (mode 1) and lost (mode 2). The won one fires, whichever
    // loaded last.
    {
        constexpr uint32_t Challenge = 0x9C67ACDC, FrontEnd = 0x0D2A3A2A;
        LevelComplete end(5.0);
        end.Loaded(0x40007000, FrontEnd, true, Challenge, Challenge, LevelComplete::ChallengeWon);
        end.Loaded(0x40007100, FrontEnd, true, Challenge, Challenge, 2);
        CHECK(end.Frame(Challenge, 0.0, Ready).trigger == 0);
        CHECK(end.Frame(Challenge, 5.0, Ready).trigger == 0x40007000);
        CHECK(end.Frame(Challenge, 6.0, Ready).trigger == 0);
    }

    // Without a chain the hub does nothing; the names hash as the game's.
    {
        LevelComplete end(5.0);
        CHECK(end.Frame(Hub, 0.0, Ready).level == 0);
        CHECK(end.Frame(Hub, 10.0, Ready).level == 0);
        CHECK(LevelComplete::Crc("Level_Hub") == Hub);
        CHECK(LevelComplete::Crc("Level_027") == Level27);
    }

    if (g_failures == 0)
        printf("ArkeyanLevelCompleteTest: all checks passed\n");
    return g_failures == 0 ? 0 : 1;
}
