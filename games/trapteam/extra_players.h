#pragma once
#include <algorithm>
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

    // A Trap Master's power at a villain fight ('Minion - Guardian Crystal Power - Switch') reaches the characters
    // behind 'Minion - Player 1' and 'Minion - Player 2' only. A run for Players 3 and 4 puts theirs there (one twice
    // when the other is not playing).
    struct SwitchCharacters
    {
        uint32_t first = 0, second = 0;
    };
    constexpr SwitchCharacters ExtraSwitchCharacters(uint32_t third, uint32_t fourth)
    {
        return { third != 0 ? third : fourth, fourth != 0 ? fourth : third };
    }
    // The power code that ran the switch then checks its own 'master switch': failed, the run was for other players'
    // characters, and the next run of that switch is for the other pair.
    constexpr bool NextSwitchForExtras(bool forExtras, bool checkPassed)
    {
        return checkPassed ? forExtras : !forExtras;
    }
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

    // `gap` units from the anchor on the character's side of it, a little above the anchor's feet.
    inline Spot Beside(Spot anchor, Spot now, float gap)
    {
        const float d = std::hypot(now.x - anchor.x, now.z - anchor.z), k = d > 1 ? gap / d : 0;
        return { anchor.x + (now.x - anchor.x) * k, anchor.y + 2, anchor.z + (now.z - anchor.z) * k };
    }

    // A bounce pad's flight is not a walk away: the stop leaves a character alone from a rise faster than FlightRise
    // units a second until it has kept its height for FlightLanded seconds (FlightLongest at most).
    constexpr float FlightRise = 25, FlightLevel = 2;
    constexpr double FlightLanded = 0.25, FlightLongest = 8;
    struct Flight
    {
        bool on = false;
        double level = 0, since = 0;
    };
    inline bool Flying(Flight& f, float rise, double dt)
    {
        if (!f.on)
        {
            if (rise > FlightRise)
                f = { true, 0, 0 };
            return f.on;
        }
        f.since += dt;
        f.level = std::fabs(rise) < FlightLevel ? f.level + dt : 0;
        if (f.level >= FlightLanded || f.since > FlightLongest)
            f.on = false;
        return f.on;
    }

    // A warp of Player 1's (a cutscene's, a teleporter's; not one back from bad ground) takes Players 3 and 4 along:
    // once Player 1 is back, each one is moved as far as Player 1 was, then FollowGap from it at most.
    constexpr float FollowGap = 6;
    inline Spot Along(Spot anchor, Spot from, Spot now)
    {
        const Spot moved{ now.x + anchor.x - from.x, now.y, now.z + anchor.z - from.z };
        return Beside(anchor, moved, std::min(FollowGap, std::hypot(moved.x - anchor.x, moved.z - anchor.z)));
    }
    // Put there in one frame (a scene's mark): farther than FollowJump across, faster than any run, and not to a menu's
    // stage far above or below.
    constexpr float FollowJump = 5, FollowSpeed = 250;
    inline bool Jumped(Spot from, Spot to, double dt)
    {
        const float across = std::hypot(to.x - from.x, to.z - from.z);
        return dt > 0 && across > FollowJump && across / dt > FollowSpeed && std::fabs(to.y - from.y) < LeashWarpHeight;
    }

    // A bounce pad launches two characters at a time: the others around it (RideReach across, RideHeight up or down)
    // ride with the first one launched, RideGap from it at most, once it has risen RideRise (no jump or knock does).
    constexpr float RideReach = 30, RideHeight = 3, RideGap = 3, RideRise = 10;
    inline bool OnPadWith(Spot launched, Spot other)
    {
        return std::hypot(other.x - launched.x, other.z - launched.z) < RideReach &&
               std::fabs(other.y - launched.y) < RideHeight;
    }
    inline Spot RideOffset(Spot launched, Spot other)
    {
        const Spot b =
            Beside(launched, other, std::min(RideGap, std::hypot(other.x - launched.x, other.z - launched.z)));
        return { b.x - launched.x, 0, b.z - launched.z };
    }

    // A hat's or a soul gem's report and its confirmation take Player 1's pad only: the others' A and B count too.
    constexpr uint16_t ButtonA = 0x1000, ButtonB = 0x2000;
    inline uint16_t ReportButtons(uint16_t first, uint16_t others) { return first | (others & (ButtonA | ButtonB)); }

    // A scene moves Player 1 in steps (up, through a floor, down to the next one): Players 3 and 4 are put by it (a
    // follow, a leash warp) only once it has kept its height (under SettleRise units a second, no jump) for SettleTime
    // seconds, or SettleLongest after it last had.
    constexpr float SettleRise = 10;
    constexpr double SettleTime = 0.25, SettleLongest = 5;
    struct Settle
    {
        Spot last;
        uint32_t character = 0;
        double still = 0, moving = 0;
    };
    inline bool Settled(Settle& s, uint32_t character, Spot p, double dt)
    {
        if (dt > 0)
        {
            const bool calm =
                s.character == character && std::fabs(p.y - s.last.y) / dt < SettleRise && !Jumped(s.last, p, dt);
            s.still = calm ? s.still + dt : 0;
            s.moving = s.still >= SettleTime ? 0 : s.moving + dt;
            s.last = p;
            s.character = character;
        }
        return s.still >= SettleTime || s.moving > SettleLongest;
    }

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
            return Beside(anchor, now, LeashLanding);
        if (last != nullptr && d > LeashStop && away(*last) < d)
            return { last->x, now.y, last->z };
        return now;
    }

    // The player (0 to 3, `in` play) whose distance across player p's own move from `last` to now[p] takes past
    // LeashStop, -1 for none: p goes back to `last`, so no one walks away from Player 3 or 4 (nor they from anyone).
    // Players 1 and 2 keep the game's tether between them; a player already out of reach (past LeashWarp across or
    // LeashWarpHeight up or down: lost, falling) holds no one.
    inline int HeldBy(const Spot (&now)[4], const bool (&in)[4], int p, Spot last)
    {
        const auto across = [](Spot a, Spot b) { return std::hypot(a.x - b.x, a.z - b.z); };
        for (int q = 0; q < 4; q++)
            if (q != p && in[q] && (p >= 2 || q >= 2) && across(last, now[q]) <= LeashWarp &&
                std::fabs(now[p].y - now[q].y) <= LeashWarpHeight)
                if (const float d = across(now[p], now[q]); d > LeashStop && across(last, now[q]) < d)
                    return q;
        return -1;
    }

    // The co-op line's pairs besides the game's own (Players 1 and 2): every pair with Player 3 or 4, both in play, in
    // the order they are drawn. Returns how many.
    struct Pair
    {
        int first = 0, second = 0;
    };
    inline int LinePairs(const bool (&in)[4], Pair (&out)[5])
    {
        int n = 0;
        for (int q = 2; q < 4; q++)
            for (int p = 0; p < q; p++)
                if (in[p] && in[q])
                    out[n++] = { p, q };
        return n;
    }
    // What the line's macro does to the two players besides the line (a warp, a rumble, its words, their off-screen
    // icons): not done for the other pairs, whose distance the tether already keeps.
    constexpr bool LineSkips(std::string_view macro)
    {
        return macro == "Portal - Warp Player to Location" || macro == "Player - Controller Rumble" ||
               macro == "UI - Announcement" || macro == "Camera - Icon - Shutdown";
    }

    // The colour of player `index`'s marker (0 to 3) as the script stores it (0xBBGGRRAA): the game's blue and red for
    // Players 1 and 2, green and yellow for 3 and 4 (as Spyro's Adventure's rings).
    constexpr uint32_t MarkerColour(uint32_t index)
    {
        constexpr uint32_t colours[4] = { 0xFF9500FF, 0x3C46FFFF, 0x3CC828FF, 0x00D2FFFF };
        return index < 4 ? colours[index] : 0;
    }
}
