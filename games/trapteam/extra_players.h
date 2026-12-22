#pragma once
#include <cmath>
#include <cstdint>
#include <string_view>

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

    // The 'character' stream keeps 4 Skylanders at once: two players', a first-time figure's magic moment and a trapped
    // villain. With four players it keeps 6, or a magic moment pushes Player 1's out and loads it again after.
    constexpr uint32_t CharacterSlots(uint32_t slots, bool four) { return four && slots == 4 ? 6 : slots; }

    // The join prompt shows while one player plays; with four players, while one to three do (the check sees one).
    constexpr uint32_t JoinPromptPlayers(uint32_t playing) { return playing >= 1 && playing < 4 ? 1 : playing; }

    // A warped player ('Portal - Warp Management') comes back once 'Minions' (the characters in the world) holds at most
    // one: the other player's, with two players. With four, that check sees one when two or three are in.
    constexpr uint32_t WarpEntryMinions(uint32_t minions) { return minions > 1 ? 1 : minions; }

    // A warp the game asks for a player back from one less than WarpRest seconds ago is dropped: with four players an
    // escalator's or the tether's warp otherwise lands them where the next one takes them, over and over.
    constexpr double WarpRest = 4;
    constexpr bool WarpHeld(double sinceEntry) { return sinceEntry >= 0 && sinceEntry < WarpRest; }

    // Players 3 and 4's panels sit above Players 1 and 2's: a panel and its portrait higher, in HUD units.
    // A panel's anchor (screen point and panel point, a nibble each, 0 to 8 across then down) moved to the top row.
    constexpr uint8_t TopAnchor(uint8_t anchor)
    {
        auto top = [](int point) { return point % 3; };
        return uint8_t(top(anchor >> 4) << 4 | top(anchor & 15));
    }
    // The player number the HUD's macros see: they lay a panel out as Player 1's (0) or Player 2's (1).
    constexpr uint32_t HudPlayer(uint32_t player) { return player % 2; }
    constexpr bool HudMacro(std::string_view name)
    {
        return name.starts_with("UI - HUD - ") || name.starts_with("MainUI - Player HUD - ");
    }
    // The height above a bottom anchor, as the height below a top one: the panel's name and portrait are above it.
    constexpr float PanelDrop = 146.f;
    constexpr float TopHeight(float height) { return PanelDrop - height; }

    // The tether holds Players 1 and 2 together ('Camera - Tether - Update': 80 units across, warped past 120 across or
    // 150 up or down); Players 3 and 4 are held to Player 1 the same way. y is up.
    struct Spot
    {
        float x = 0, y = 0, z = 0;
    };
    constexpr float LeashStop = 80, LeashWarp = 120, LeashWarpHeight = 150, LeashLanding = 40;

    // Where the character goes: back by Player 1 (LeashLanding units away, `warped`) when left too far across or below,
    // its last place when its own move takes it farther than the stop (Player 1 walking away does not drag it), else
    // where it is. Player 1 far below (falling, or being put back by the game) moves no one.
    inline Spot Leash(Spot anchor, Spot now, const Spot* last, bool& warped)
    {
        warped = false;
        if (now.y - anchor.y > LeashWarpHeight)
            return now;
        const auto away = [&](const Spot& q) { return std::hypot(q.x - anchor.x, q.z - anchor.z); };
        const float d = away(now);
        warped = d > LeashWarp || anchor.y - now.y > LeashWarpHeight;
        if (warped)
        {
            const float k = d > 1 ? LeashLanding / d : 0;
            return { anchor.x + (now.x - anchor.x) * k, anchor.y + 2, anchor.z + (now.z - anchor.z) * k };
        }
        if (last != nullptr && d > LeashStop && away(*last) < d)
            return { last->x, now.y, last->z };
        return now;
    }

    // The colour of player `index`'s marker (0 to 3) as the script stores it (0xBBGGRRAA): the game's blue and red for
    // Players 1 and 2, green and yellow for 3 and 4 (as Spyro's Adventure's rings).
    constexpr uint32_t MarkerColour(uint32_t index)
    {
        constexpr uint32_t colours[4] = { 0xFF9500FF, 0x3C46FFFF, 0x3CC828FF, 0x00D2FFFF };
        return index < 4 ? colours[index] : 0;
    }
}
