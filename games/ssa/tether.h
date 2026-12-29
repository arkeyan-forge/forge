#pragma once

// Spyro's Adventure: the tether that keeps Players 3 and 4 with the others (extra_players.cpp). The camera frames every
// player, but its edge stops a walker; no player's own move takes them past LeashStop across from another (a pair with
// Player 3 or 4), and no one is pulled along. Players 1 and 2 keep the game's own pull between them. No game data.
#include <cmath>

namespace ssatether
{
    // A place in the world: x and y across, z up (a character's node +52).
    struct Spot
    {
        float x = 0, y = 0, z = 0;
    };

    // In level_027 the camera's edge stops a walker some 25 across from the others (its reach, 0x82C4DAA8 +384, is
    // 26): the tether stops them first, past the 22 where the game's link line is fully drawn. Player 3 or 4 farther
    // than LostAcross from everyone, or LostHeight up or down (the game's own height for Players 1 and 2), is put back
    // LandingOffset from the nearest, a little above.
    constexpr float LeashStop = 23, LostAcross = 40, LostHeight = 15, LandingOffset = 1.5f, LandingRise = 1;
    // A pad left idle this long while holding another back: its player is put by the one held.
    constexpr float HoldFor = 5, HoldGap = 0.5f; // a hold counts on through gaps this short
    // After a spawn, a scene or a menu: no tether this long.
    constexpr float QuietFor = 1;

    inline float Across(Spot a, Spot b) { return std::hypot(a.x - b.x, a.y - b.y); }

    // The player (0 to 3, `in` play) whose distance across player p's move from `last` to now[p] takes past LeashStop,
    // -1 for none: p goes back to `last`. Moving closer is never held.
    inline int HeldBy(const Spot (&now)[4], const bool (&in)[4], int p, Spot last)
    {
        for (int q = 0; q < 4; q++)
            if (q != p && in[q] && (p >= 2 || q >= 2))
                if (const float d = Across(now[p], now[q]); d > LeashStop && Across(last, now[q]) < d)
                    return q;
        return -1;
    }

    // The nearest other player in play to p when p is farther than LostAcross across or LostHeight up or down from
    // every one; -1: not lost.
    inline int LostFrom(const Spot (&now)[4], const bool (&in)[4], int p)
    {
        int nearest = -1;
        for (int q = 0; q < 4; q++)
        {
            if (q == p || !in[q])
                continue;
            if (Across(now[p], now[q]) <= LostAcross && std::fabs(now[p].z - now[q].z) <= LostHeight)
                return -1;
            if (nearest < 0 || Across(now[p], now[q]) < Across(now[p], now[nearest]))
                nearest = q;
        }
        return nearest;
    }

    // A walk covers some 8 units a second, a fall less than 40: a step farther than WarpStep and faster than
    // WarpSpeed is the game's move (a warp, a respawn, a scene). Both, since a hitch of a few frames lets a walk cover 2.
    constexpr float WarpStep = 3, WarpSpeed = 60;
    inline bool Warped(Spot from, Spot to, float dt)
    {
        const float d = std::hypot(Across(from, to), to.z - from.z);
        return d > WarpStep && dt > 0 && d / dt > WarpSpeed;
    }

    // A hero carried higher than LaunchHeight above where it last moved slowly up or down (a jump rises some 3, a walk
    // up a slope less than SteadyRise a second) flies (a launch pad) until it stays level LevelFor (FlightFor at most):
    // no one is held by or put next to a flying hero.
    constexpr float LaunchHeight = 6, SteadyRise = 5, LevelStep = 0.05f, LevelFor = 0.25f, FlightFor = 6;
    struct Flight
    {
        float ground = 0, since = -1, levelSince = -1;
    };
    inline bool Flying(Flight& f, float z, float rise, float dt, float now)
    {
        if (f.since < 0)
        {
            if (dt > 0 && std::fabs(rise) / dt < SteadyRise)
                f.ground = z;
            else if (z - f.ground > LaunchHeight)
                f.since = now;
            return f.since >= 0;
        }
        if (std::fabs(rise) >= LevelStep)
            f.levelSince = -1;
        else if (f.levelSince < 0)
            f.levelSince = now;
        if ((f.levelSince >= 0 && now - f.levelSince >= LevelFor) || now - f.since >= FlightFor)
            f = { z, -1, -1 };
        return f.since >= 0;
    }

    // The one of Players 1 and 2 moved by the game (`warped`, from `before`) that took it more than WarpStep farther
    // from Player 3 or 4 (p), past LeashStop, with no other of them within LeashStop: p follows it. -1: p stays.
    inline int FollowWarp(
        const Spot (&now)[4], const bool (&in)[4], const bool (&warped)[2], const Spot (&before)[4], int p)
    {
        int to = -1;
        for (int q = 0; q < 2; q++)
        {
            if (!in[q])
                continue;
            if (Across(now[p], now[q]) <= LeashStop)
                return -1;
            if (warped[q] && to < 0 && Across(now[p], now[q]) > Across(now[p], before[q]) + WarpStep)
                to = q;
        }
        return to;
    }

    // Where a hero put back goes: LandingOffset from `anchor`, on its side, a little above.
    inline Spot Beside(Spot anchor, Spot from)
    {
        const float d = Across(anchor, from), k = d > 0.01f ? LandingOffset / d : 0;
        return { anchor.x + (from.x - anchor.x) * k, anchor.y + (from.y - anchor.y) * k, anchor.z + LandingRise };
    }
}
