// When a trapped hero is put back (games/spyros-adventure/ssa/trapped_hero.h), at 30 and 60 steps a second. Made-up places, no game
// data: ./ArkeyanSsaTrappedHeroTest
#include "trapped_hero.h"
#include <cstdio>
#include <vector>

using namespace ssatrap;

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

    const Contact Ground = { { 0, 0, 1 }, true };
    // The place of #728: a wall and a 45 degree slope facing each other.
    const Contact Wall = { { -0.28f, 0.96f, 0 }, true }, Slope = { { 0.26f, -0.66f, 0.71f }, true };
    const Contact SideWall = { { 0.96f, 0.28f, 0 }, true }; // square to Wall: a corner
    const Contact Block = { { 0.26f, -0.96f, 0 }, true }; // a push block facing Wall
    const Contact Enemy = { { 0.26f, -0.96f, 0 }, false };

    struct Hero
    {
        Detector detector;
        int fps;
        Vec at, back;
        int releases = 0;
        float releasedAfter = 0;

        explicit Hero(int rate) : fps(rate) {}

        // `seconds` with the stick at (x, y), the hero moving `vx`, `vy`, `vz` a second. `refused`: by the edge guard.
        void Run(float seconds, float x, float y, const std::vector<Contact>& contacts, bool refused = false,
            float vx = 0, float vy = 0, float vz = 0)
        {
            const float dt = 1.0f / float(fps);
            const int steps = int(seconds * float(fps) + 0.5f);
            for (int i = 0; i < steps; i++)
            {
                at = { at.x + vx * dt, at.y + vy * dt, at.z + vz * dt };
                if (detector.Update({ dt, x, y, at, contacts.data(), int(contacts.size()), refused }, back))
                {
                    releases++;
                    releasedAfter = float(i + 1) * dt;
                }
            }
        }

        // Walks 5 along x on open ground, then falls into the trap 2 farther.
        void WalkIn()
        {
            Run(1, 1, 0, { Ground }, false, 5);
            Run(0.4f, 1, 0, {}, false, 5, 0, -1);
        }
    };

    // Both ways, a little over a second in all.
    void Struggle(Hero& hero, const std::vector<Contact>& contacts, bool refused, float vz = 0)
    {
        hero.Run(0.6f, 1, 0, contacts, refused, 0, 0, vz);
        hero.Run(0.6f, -1, 0, contacts, refused, 0, 0, vz);
    }

    void Trap(int fps)
    {
        Hero hero(fps);
        hero.WalkIn();
        hero.Run(0.5f, 1, 0, { Wall, Slope }, true);
        EXPECT(hero.releases == 0);
        hero.Run(0.6f, -1, 0, { Wall, Slope }, true);
        EXPECT(hero.releases == 1);
        EXPECT(hero.releasedAfter > 0.45f && hero.releasedAfter < 0.55f); // 1 s in all, at 30 and at 60
        EXPECT(hero.back.x >= 3 && hero.back.x <= 4.01f && hero.back.z == 0); // 1 to 2 before the fall at 5

        // Not at once again: another second, tried both ways.
        hero.Run(0.4f, 1, 0, { Wall, Slope }, true);
        hero.Run(0.4f, -1, 0, { Wall, Slope }, true);
        EXPECT(hero.releases == 1);

        // Two walls that do not face each other, and the ground between them, hold a hero as well.
        for (const std::vector<Contact>& contacts : { std::vector<Contact>{ Wall }, { Ground, Wall, SideWall } })
        {
            Hero other(fps);
            other.WalkIn();
            Struggle(other, contacts, true);
            EXPECT(other.releases == 1);
        }

        // A step on the rim is no free place: the hero would fall in again from there.
        Hero rim(fps);
        rim.WalkIn();
        rim.at.x -= 1.5f;
        rim.Run(1.0f / float(fps), 1, 0, { Ground });
        rim.at.x += 1.5f;
        Struggle(rim, { Wall, Slope }, true);
        EXPECT(rim.releases == 1 && rim.back.x <= 5.01f);
        rim.at = rim.back; // and it falls in again, two units on
        rim.Run(1.0f / float(fps), 1, 0, { Ground });
        rim.at.x += 2;
        Struggle(rim, { Wall, Slope }, true);
        EXPECT(rim.releases == 2 && rim.back.x <= 5.01f);

        // The guard lets one step of five pass, and flat ground there does not make the trap a free place.
        Hero flicker(fps);
        flicker.WalkIn();
        for (int i = 0; i < 100; i++)
        {
            flicker.Run(4.0f / float(fps), i % 10 < 5 ? 1.0f : -1.0f, 0, { Wall, Slope }, true);
            flicker.Run(1.0f / float(fps), i % 10 < 5 ? 1.0f : -1.0f, 0, { Ground });
        }
        EXPECT(flicker.releases > 0 && Distance(flicker.back, flicker.at) >= 1);
    }

    void NotTrapped(int fps)
    {
        const struct
        {
            std::vector<Contact> contacts;
            bool refused;
        } places[] = {
            { { Ground, Wall }, false }, // a plain wall
            { { Ground, Wall, SideWall }, false }, // a corner
            { { Ground, Wall, Slope }, false }, // the foot of a slope, facing a wall
            { { Ground, Wall, Block }, false }, // a block pushed towards it
            { { Ground, Block }, false },
            { { Wall, Slope, Enemy }, true }, // something that moves holds the hero
            { { Ground }, false }, // held by something else: a talk, a cannon
            { { Ground }, true }, // the edge of a cliff, nothing around
            { {}, true }, // in the air
        };
        for (const auto& place : places)
        {
            Hero hero(fps);
            hero.WalkIn();
            for (int i = 0; i < 10; i++)
                hero.Run(0.5f, i % 2 ? 1.0f : -1.0f, 0, place.contacts, place.refused);
            EXPECT(hero.releases == 0);
        }

        // The edge of a cliff beside a wall: refused one way only, for as long as it is pushed; then it walks away.
        Hero oneWay(fps);
        oneWay.WalkIn();
        oneWay.Run(5, 1, 0, { Ground, Wall }, true);
        EXPECT(oneWay.releases == 0);
        oneWay.Run(0.3f, -1, 0, { Ground, Wall }, true); // it takes a moment to turn
        oneWay.Run(1, -1, 0, { Ground, Wall }, false, -5);
        EXPECT(oneWay.releases == 0);

        // The stick let go.
        Hero idle(fps);
        idle.WalkIn();
        idle.Run(0.3f, 1, 0, { Wall, Slope }, true);
        idle.Run(0.3f, -1, 0, { Wall, Slope }, true);
        idle.Run(10, 0, 0, { Wall, Slope }, true);
        EXPECT(idle.releases == 0);

        // Carried along (a moving platform).
        Hero moving(fps);
        moving.WalkIn();
        for (int i = 0; i < 5; i++)
            Struggle(moving, { Wall, Slope }, true, 3);
        EXPECT(moving.releases == 0);

        // No free place yet, or one the game took the hero far from.
        Hero lost(fps);
        Struggle(lost, { Wall, Slope }, true);
        EXPECT(lost.releases == 0);
        Hero moved(fps);
        moved.WalkIn();
        moved.at.x += 50;
        Struggle(moved, { Wall, Slope }, true);
        EXPECT(moved.releases == 0);
    }
}

int main()
{
    for (const int fps : { 30, 60 })
    {
        Trap(fps);
        NotTrapped(fps);
    }
    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
