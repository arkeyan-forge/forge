#pragma once
#include <cmath>
#include <cstdint>

namespace trapteam
{
    // [trapteam] four_players, off in online play: Players 3 and 4 on this computer (extra_players.cpp).
    bool FourPlayers();

    // The start-up script asks for two player records in an empty list: four instead, when Players 3 and 4 are on.
    constexpr uint32_t PlayerRecords(uint32_t asked, uint32_t current, bool playerRecord, bool four)
    {
        return four && playerRecord && asked == 2 && current == 0 ? 4 : asked;
    }

    // The portal takes as many characters as players playing, capped by the mode: the story's 2 becomes 4.
    constexpr uint32_t CharacterCap(uint32_t cap) { return cap == 2 ? 4 : cap; }

    // Players 3 and 4's panels sit above Players 1 and 2's: a panel and its portrait higher, in HUD units.
    constexpr float PanelRaise = 150.f;
    constexpr float RaisedPanel(float height) { return height + PanelRaise; }

    // The tether holds Players 1 and 2 together ('Camera - Tether - Update': 80 units across, warped past 120 across or
    // 150 up or down); Players 3 and 4 are held to Player 1 the same way. y is up.
    struct Spot
    {
        float x = 0, y = 0, z = 0;
    };
    constexpr float LeashStop = 80, LeashWarp = 120, LeashWarpHeight = 150, LeashLanding = 8;

    // Where the character goes: back by Player 1 (LeashLanding units away, `warped`) when left too far, its last place
    // when its own move takes it farther than the stop (Player 1 walking away does not drag it), else where it is.
    inline Spot Leash(Spot anchor, Spot now, const Spot* last, bool& warped)
    {
        const auto away = [&](const Spot& q) { return std::hypot(q.x - anchor.x, q.z - anchor.z); };
        const float d = away(now);
        warped = d > LeashWarp || std::fabs(now.y - anchor.y) > LeashWarpHeight;
        if (warped)
        {
            const float k = d > 1 ? LeashLanding / d : 0;
            return { anchor.x + (now.x - anchor.x) * k, anchor.y + 2, anchor.z + (now.z - anchor.z) * k };
        }
        if (last != nullptr && d > LeashStop && away(*last) < d)
            return { last->x, now.y, last->z };
        return now;
    }
}
