// Checks the test-only level end of the Lux engine (engines/lux/level_complete.h): which of the loaded level triggers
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
        CHECK(end.Frame(Level27, 0.0, Ready) == 0);
        CHECK(end.Frame(Level27, 1000.0, Ready) == 0);
    }

    // The hub's trigger leads nowhere (next 0): it never fires.
    {
        LevelComplete end(1.0);
        end.Loaded(0x40001630, 0, true, Hub, Hub);
        CHECK(end.Frame(Hub, 0.0, Ready) == 0);
        CHECK(end.Frame(Hub, 10.0, Ready) == 0);
    }

    // The level's completing trigger fires once, `delay` seconds after the level's first frame.
    {
        LevelComplete end(30.0);
        end.Loaded(0x40001000, Hub, true, Level27, Level27);
        CHECK(end.Frame(Level27, 100.0, Ready) == 0);
        CHECK(end.Frame(Level27, 129.9, Ready) == 0);
        CHECK(end.Frame(Level27, 130.0, Ready) == 0x40001000);
        CHECK(end.Frame(Level27, 131.0, Ready) == 0);
        CHECK(end.Frame(Level27, 500.0, Ready) == 0);
    }

    // Not while the game is paused or the hero's controls are locked (a cinematic): it waits for them to free.
    {
        LevelComplete end(10.0);
        end.Loaded(0x40001000, Hub, true, Level27, Level27);
        CHECK(end.Frame(Level27, 0.0, Ready) == 0);
        CHECK(end.Frame(Level27, 20.0, LevelComplete::Free{ false }) == 0);
        CHECK(end.Frame(Level27, 21.0, Ready) == 0x40001000);
    }

    // A trigger that does not complete its level, or leads back into it (level_018 has one), never fires.
    {
        LevelComplete end(5.0);
        end.Loaded(0x40002000, Level18, true, Level18, Level18);
        end.Loaded(0x40002100, Hub, false, Level18, Level18);
        CHECK(end.Frame(Level18, 0.0, Ready) == 0);
        CHECK(end.Frame(Level18, 50.0, Ready) == 0);
        end.Loaded(0x40002200, Hub, true, Level18, Level18);
        CHECK(end.Frame(Level18, 51.0, Ready) == 0x40002200);
    }

    // The hub has no trigger of its own: the level's left from before never fires there (it leads to the hub), nor in
    // a level loaded later.
    {
        LevelComplete end(5.0);
        end.Loaded(0x40001000, Hub, true, Level27, Level27);
        CHECK(end.Frame(Level27, 0.0, Ready) == 0);
        CHECK(end.Frame(Level27, 10.0, Ready) == 0x40001000);
        CHECK(end.Frame(Hub, 20.0, Ready) == 0);
        CHECK(end.Frame(Hub, 100.0, Ready) == 0);
        CHECK(end.Frame(Level10, 110.0, Ready) == 0);
        CHECK(end.Frame(Level10, 200.0, Ready) == 0);
    }

    // Triggers loaded while the level manager still names the level left (current) count by the level asked for.
    {
        LevelComplete end(5.0);
        end.Loaded(0x40003000, Kaos, true, Hub, Level10);
        CHECK(end.Frame(Level10, 0.0, Ready) == 0);
        CHECK(end.Frame(Level10, 5.0, Ready) == 0x40003000);
        // Kaos' arena, then back in the hub: the old trigger leads to the arena, the arena's own to the hub.
        end.Loaded(0x40003100, Hub, true, Level10, Kaos);
        CHECK(end.Frame(Kaos, 6.0, Ready) == 0);
        CHECK(end.Frame(Kaos, 11.0, Ready) == 0x40003100);
        CHECK(end.Frame(Hub, 12.0, Ready) == 0);
        CHECK(end.Frame(Hub, 30.0, Ready) == 0);
    }

    // No level asked for any more when the trigger loads: the level manager's current one counts.
    {
        LevelComplete end(5.0);
        end.Loaded(0x40004000, Hub, true, Level27, 0);
        CHECK(end.Frame(Level27, 0.0, Ready) == 0);
        CHECK(end.Frame(Level27, 5.0, Ready) == 0x40004000);
    }

    // A level played again (a retry, or the hub and back) fires its newest trigger, once per visit.
    {
        LevelComplete end(5.0);
        end.Loaded(0x40001000, Hub, true, Level27, Level27);
        CHECK(end.Frame(Level27, 0.0, Ready) == 0);
        CHECK(end.Frame(Level27, 5.0, Ready) == 0x40001000);
        CHECK(end.Frame(Hub, 6.0, Ready) == 0);
        end.Loaded(0x40005000, Hub, true, Hub, Level27);
        CHECK(end.Frame(Level27, 10.0, Ready) == 0);
        CHECK(end.Frame(Level27, 15.0, Ready) == 0x40005000);
        CHECK(end.Frame(Level27, 16.0, Ready) == 0);
    }

    // The list keeps the newest triggers only.
    {
        LevelComplete end(1.0);
        for (uint32_t i = 0; i < LevelComplete::Kept + 10; i++)
            end.Loaded(0x50000000 + i * 0x100, Hub, true, Level10, Level10);
        CHECK(end.Frame(Level10, 0.0, Ready) == 0);
        CHECK(end.Frame(Level10, 1.0, Ready) == 0x50000000 + (LevelComplete::Kept + 9) * 0x100);
    }

    if (g_failures == 0)
        printf("ArkeyanLevelCompleteTest: all checks passed\n");
    return g_failures == 0 ? 0 : 1;
}
