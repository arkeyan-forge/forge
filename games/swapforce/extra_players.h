#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// Players 3 and 4 in Swap Force (extra_players.cpp, games/swapforce/docs/players.md): the rules the hooks follow,
// checked by SFPlayersTest.
namespace sfplayers
{
    // [swapforce] four_players, off in online play.
    bool FourPlayers();

    // The player (3 or 4) whose join waits for a figure, 0: none. Main thread: the adapter's portal prompt asks for it,
    // so the Toy Box opens on that player's seat for their controller.
    int WaitingPlayer();
    // The player the portal screen asks (its +0x148): Player 2's index stands for Player 3's or 4's while the screen
    // runs for them.
    uint32_t ScreenPlayer(uint32_t player);

    // The character manager keeps two players' characters: a hero slot and a sub for each swapper half, each with a
    // heap of its own named by an id (Player 1's hero 0x44, halves 0x46 0x47 ...). Players 3 and 4's characters
    // register in a slot of their own: the same ids are given to the game, the heaps behind them are the spare ids'.
    constexpr uint32_t SlotIds[6] = { 0x44, 0x38, 0x46, 0x47, 0x3A, 0x3B };
    constexpr uint32_t SpareIds[2][6] = { { 0x21, 0x22, 0x23, 0x24, 0x25, 0x26 },
        { 0x27, 0x29, 0x2E, 0x2F, 0x1E, 0x1F } };

    // Players 1 and 2's heroes live in heaps 0x42 and 0x43 (MP_HERO0, MP_HERO1); Players 3 and 4 get heaps of the
    // same size under ids the game leaves to its default heap.
    constexpr uint32_t PlayerTwoHeroHeap = 0x43;
    constexpr uint32_t HeroHeaps[2] = { 0x2C, 0x2D };
    // Players 3 and 4's character sounds go to MP_SOUND (heap 0x33, 3.5 MB; Players 1 and 2 have sound heaps of their
    // own): three swappers and a figure ran it out. With four players it gets this much more, and so does the pool it
    // comes from (the console's system reserve is free here).
    constexpr uint32_t SoundHeap = 0x33;
    constexpr uint32_t ExtraSoundBytes = 0x380000;
    constexpr uint32_t ExtraPoolBytes = 32u << 20; // the physical pool grows by this with four players

    // The extra player (0: Player 3, 1: Player 4) a spare id belongs to, or -1.
    constexpr int SpareOwner(uint32_t id)
    {
        for (int e = 0; e < 2; e++)
            for (uint32_t spare : SpareIds[e])
                if (id == spare)
                    return e;
        return -1;
    }
    // The slot id a spare id stands for, or the id itself.
    constexpr uint32_t SlotIdOf(uint32_t id)
    {
        for (const auto& ids : SpareIds)
            for (int i = 0; i < 6; i++)
                if (id == ids[i])
                    return SlotIds[i];
        return id;
    }
    // The spare id an extra player has for a slot id, or the id itself.
    constexpr uint32_t SpareOf(int extra, uint32_t id)
    {
        for (int i = 0; i < 6; i++)
            if (id == SlotIds[i])
                return SpareIds[extra][i];
        return id;
    }

    // An asset key is "<heap id>:<name>", the id in decimal. The key of the same asset in an extra player's heap, or
    // an empty string when the key names no slot id.
    inline std::string SpareKey(std::string_view key, int extra)
    {
        const size_t colon = key.find(':');
        if (colon == std::string_view::npos || colon == 0 || colon > 3)
            return {};
        uint32_t id = 0;
        for (size_t i = 0; i < colon; i++)
        {
            if (key[i] < '0' || key[i] > '9')
                return {};
            id = id * 10 + uint32_t(key[i] - '0');
        }
        const uint32_t spare = SpareOf(extra, id);
        if (spare == id)
            return {};
        return std::to_string(spare) + std::string(key.substr(colon));
    }

    // Which controller may join as Player 3 or 4: one the game gives no player (seat), that no extra player has, once
    // Players 1 and 2 both play (with Player 2's seat free the game takes the controller itself).
    constexpr bool MayJoin(int pad, int seatPad0, int seatPad1, int extraPad0, int extraPad1)
    {
        return seatPad0 >= 0 && seatPad1 >= 0 && pad != seatPad0 && pad != seatPad1 && pad != extraPad0 &&
               pad != extraPad1;
    }
    // Players 3 and 4 join and play in Story mode only (the game mode's flags, eGM_Story 1): Battle Mode and the other
    // arena modes stay one against one, the Swap Zones (eGM_TurboZones 1024) and lock puzzles (eGM_LockPick 2048) are
    // played alone.
    constexpr uint32_t ModeStory = 1;
    constexpr bool ModeTakesFour(uint32_t mode) { return mode == ModeStory; }
    // The extra player a join takes: Player 3 first, or -1 when both play.
    constexpr int FreeExtra(bool player3, bool player4) { return !player3 ? 0 : !player4 ? 1 : -1; }
    // A join waits this long for a figure, then lapses.
    constexpr double JoinWait = 60;
    // The figure is claimed once no tag changed for this long: a swapper's halves come one tag at a time, and the game
    // pairs them only while the entry they make is nobody's.
    constexpr double ClaimSettle = 1.0;
    constexpr bool Settled(double now, double tagChangedAt) { return now - tagChangedAt >= ClaimSettle; }

    // A place in the world: x and y across, z up (a hero's at +0x28).
    struct Spot
    {
        float x = 0, y = 0, z = 0;
    };
    // The camera frames Players 1 and 2: Players 3 and 4 are held within this of Player 1, and put back by Player 1
    // when left farther across or up or down (a flying Player 1 hovers some 400 above the ground).
    constexpr float LeashStop = 450, LeashWarp = 750, LeashWarpHeight = 1000, LeashLanding = 40, LandingRise = 20;
    // A Skylander out of health lies down this long before its player is asked for another figure.
    constexpr double DownFor = 3;
    // A hero just spawned stands at the world's origin until the game places it: no leash that long.
    constexpr double LeashAfterSpawn = 2;

    // Player 3's or 4's hero counts in the camera's aim only this near Players 1 and 2's centre: where the leash leaves
    // it.
    inline bool InFrame(Spot centre, Spot hero)
    {
        return std::hypot(hero.x - centre.x, hero.y - centre.y) <= LeashWarp &&
               std::fabs(hero.z - centre.z) <= LeashWarpHeight;
    }

    // Where Player 3's or 4's hero arrives: behind Player 1 (facing yaw: x cos, y sin), as high above as the game holds
    // an arriving Skylander (Player 2's, 150). Put just above the floor, it fell through the tutorial ship's deck once
    // the portal screen let it go.
    constexpr float ArrivalRise = 150;
    inline Spot Behind(Spot anchor, float yaw)
    {
        return { anchor.x - LeashLanding * std::cos(yaw), anchor.y - LeashLanding * std::sin(yaw),
            anchor.z + ArrivalRise };
    }

    // After arriving, a hero is watched this long; standing this far below the lower of Players 1 and 2 (a flying one
    // hovers some 400 up) it fell through the floor, and is put back up to this many times.
    constexpr double LandingWatch = 20;
    constexpr float FallThroughDepth = 300;
    constexpr int LandingTries = 2;
    constexpr bool FellThrough(float lowerZ, float z) { return z < lowerZ - FallThroughDepth; }

    // Where the hero goes: back by Player 1 (LeashLanding units away, `warped`) when left too far, its last place when
    // its own move takes it past the stop (Player 1 walking away does not drag it), else where it is.
    inline Spot Leash(Spot anchor, Spot now, const Spot* last, bool& warped)
    {
        const auto away = [&](const Spot& q) { return std::hypot(q.x - anchor.x, q.y - anchor.y); };
        const float d = away(now);
        warped = d > LeashWarp || std::fabs(now.z - anchor.z) > LeashWarpHeight;
        if (warped)
        {
            const float k = d > 1 ? LeashLanding / d : 0;
            return { anchor.x + (now.x - anchor.x) * k, anchor.y + (now.y - anchor.y) * k, anchor.z + LandingRise };
        }
        if (last != nullptr && d > LeashStop && away(*last) < d)
            return { last->x, last->y, now.z };
        return now;
    }

    // Rings: Players 3 and 4 get Players 1 and 2's (light blue and red, each a small picture of one colour, the number
    // is part of the ring's shape), and the renderer gives the draws at their feet that picture repainted green and
    // yellow (d3d/place_swap.h), as bright as the colour it replaces. RGBA8, R in the low byte.
    constexpr uint32_t RingPictureSize = 16;
    constexpr float RingPlaceRadius = 20;
    inline bool RepaintRing(std::vector<uint32_t>& rgba, uint32_t width, uint32_t height)
    {
        if (width > RingPictureSize || height > RingPictureSize || rgba.empty())
            return false;
        const uint32_t first = rgba[0];
        const int r = int(first & 0xFF), g = int((first >> 8) & 0xFF), b = int((first >> 16) & 0xFF);
        for (uint32_t v : rgba)
            if (std::abs(int(v & 0xFF) - r) > 8 || std::abs(int((v >> 8) & 0xFF) - g) > 8 ||
                std::abs(int((v >> 16) & 0xFF) - b) > 8)
                return false;
        const bool blue = b > r + 60 && g > r + 40, red = r > 2 * g + 40 && r > 2 * b + 40;
        if (!blue && !red)
            return false;
        const uint32_t peak = uint32_t(blue ? b : r);
        // Player 2's red is darker than it shows: the yellow is made brighter to show as bright.
        const uint32_t nr = blue ? peak / 5 : std::min(255u, peak * 8 / 5),
                       ng = blue ? peak : std::min(255u, peak * 7 / 5), nb = blue ? peak / 4 : 0;
        for (uint32_t& v : rgba)
            v = (v & 0xFF000000u) | (nb << 16) | (ng << 8) | nr;
        return true;
    }
}
