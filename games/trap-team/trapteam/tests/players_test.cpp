// Players 3 and 4's rules (extra_players.h): no disc, translated code or window.
#include "extra_players.h"
#include "marker_digits.h"
#include "portal_prompt.h"
#include <cmath>
#include <cstdio>
#include <vector>

namespace
{
    int failures = 0;
    void Check(bool condition, const char* text)
    {
        if (!condition)
        {
            fprintf(stderr, "FAIL: %s\n", text);
            ++failures;
        }
    }
}

int main()
{
    using namespace trapteam;
    Check(PlayerRecords(2, 0, true, true) == 4, "the start-up script's two records become four");
    Check(PlayerRecords(2, 0, true, false) == 2, "two records with Players 3 and 4 off");
    Check(PlayerRecords(2, 2, true, true) == 2, "a list already made is left alone");
    Check(PlayerRecords(2, 0, false, true) == 2, "another list of two is left alone");
    Check(PlayerRecords(3, 0, true, true) == 3, "another count is left alone");
    Check(CharacterCap(2) == 4, "the story's two characters become four");
    Check(CharacterCap(1) == 1 && CharacterCap(4) == 4, "other caps are left alone");
    Check(CharacterSlots(4, true) == 6 && CharacterSlots(4, false) == 4, "six Skylanders streamed with four players");
    Check(CharacterSlots(2, true) == 2, "another slot count is left alone");
    Check(JoinPromptPlayers(1) == 1 && JoinPromptPlayers(2) == 1 && JoinPromptPlayers(3) == 1, "join prompt to three");
    Check(CaptionPlayer("need toy", 2) == "PLAYER THREE" && CaptionPlayer("need toy", 3) == "PLAYER FOUR",
        "our portal text for Players 3 and 4");
    Check(CaptionPlayer("need toy", 0).empty() && CaptionPlayer("need toy", 1).empty() &&
              CaptionPlayer("object undefined", 2).empty(),
        "the game's own text for Players 1 and 2, and on other screens");
    Check(
        PlayerLine(6, 3) == "PLAYER THREE" && PlayerLine(8, 3) == "JOUEUR TROIS" && PlayerLine(8, 4) == "JOUEUR QUATRE",
        "Player 3's and 4's line in the game's language");
    Check(PlayerLine(20, 4) == "PLAYER FOUR" && PlayerLine(0, 3) == "PLAYER THREE", "English where no words are known");
    for (uint32_t language = 0; language < 32; language++)
        for (int player = 3; player <= 4; player++)
            for (const char c : PlayerLine(language, player))
                Check(c == ' ' || (c >= 'A' && c <= 'Z'), "only letters the 3D font has");
    {
        std::vector<float> twoLines, oneLine;
        for (int k = 0; k <= 14; k++)
        {
            twoLines.push_back(0.05f * float(k)); // the second line, 0 to 0.7
            twoLines.push_back(0.95f + 0.05f * float(k)); // the first, 0.95 to 1.65
            oneLine.push_back(0.05f * float(k));
        }
        const float floor = TopLineFloor(twoLines);
        Check(floor > 0.7f && floor < 0.95f, "the top line of a two-line text is cut above the widest gap");
        Check(TopLineFloor(oneLine) > 1e29f && TopLineFloor({}) > 1e29f, "no top line in one line or none");
    }
    Check(JoinPromptPlayers(0) == 0 && JoinPromptPlayers(4) == 4, "no join prompt with none or four");
    Check(WarpHeld(0) && WarpHeld(3.9) && !WarpHeld(4) && !WarpHeld(-1), "a warp held for 4 s after a return");
    Check(WarpEntryMinions(0) == 0 && WarpEntryMinions(1) == 1 && WarpEntryMinions(3) == 1,
        "a warped player comes back with up to three others in the world");
    Check(ExtraSwitchCharacters(3, 4).first == 3 && ExtraSwitchCharacters(3, 4).second == 4 &&
              ExtraSwitchCharacters(0, 4).first == 4 && ExtraSwitchCharacters(3, 0).second == 3,
        "a power switch for Players 3 and 4, or for the one playing");
    Check(!NextSwitchForExtras(false, true) && NextSwitchForExtras(false, false) && NextSwitchForExtras(true, true) &&
              !NextSwitchForExtras(true, false),
        "a power switch whose check failed runs for the other players next");
    Check(
        TopAnchor(0x66) == 0x00 && TopAnchor(0x88) == 0x22 && TopAnchor(0x22) == 0x22, "panels go to the top corners");
    Check(TopHeight(96.f) == PanelDrop - 96.f, "a panel's height turns down once");
    Check(HudPlayer(2) == 0 && HudPlayer(3) == 1 && HudPlayer(1) == 1 && HudPlayer(0) == 0,
        "Player 3's HUD is Player 1's");
    Check(HudMacro("UI - HUD - Minion HUD - Create") &&
              HudMacro("MainUI - Player HUD - Replace Message - Update Messages") &&
              !HudMacro("Portal - Player Interface - Logic Macro"),
        "only the HUD's macros");
    const Spot p1{ 0, 10, 0 };
    bool warped = false;
    Spot to = Leash(p1, Spot{ 50, 10, 0 }, nullptr, warped);
    Check(!warped && to.x == 50, "a character near Player 1 stays where it is");
    const Spot was{ 79, 10, 0 };
    to = Leash(p1, Spot{ 85, 10, 0 }, &was, warped);
    Check(!warped && to.x == 79, "past the stop, a move away is undone");
    const Spot further{ 90, 10, 0 };
    to = Leash(p1, Spot{ 85, 10, 0 }, &further, warped);
    Check(!warped && to.x == 85, "past the stop, a move back is kept");
    to = Leash(p1, Spot{ 200, 10, 0 }, nullptr, warped);
    Check(warped && std::fabs(to.x - LeashLanding) < 0.01f && to.y == 12, "left too far: back by Player 1");
    {
        const bool all[4] = { true, true, true, true };
        const Spot now[4] = { { 0, 10, 0 }, { 85, 10, 0 }, { 40, 10, 0 }, { 0, 10, 0 } };
        Check(HeldBy(now, all, 1, Spot{ 75, 10, 0 }) == 3, "Player 2 walking away from Player 4 stops");
        Check(HeldBy(now, all, 1, Spot{ 90, 10, 0 }) == -1, "a walk back toward the others is kept");
        const bool two[4] = { true, true, false, false };
        Check(HeldBy(now, two, 1, Spot{ 75, 10, 0 }) == -1, "Players 1 and 2 keep the game's tether");
        const Spot fallen[4] = { { 0, 10, 0 }, { 85, 10, 0 }, { 40, 10, 0 }, { 0, -300, 0 } };
        Check(HeldBy(fallen, all, 1, Spot{ 75, 10, 0 }) == -1, "a fallen player holds no one");
        const Spot lost[4] = { { 0, 10, 0 }, { 85, 10, 0 }, { 40, 10, 0 }, { 600, 10, 0 } };
        Check(HeldBy(lost, all, 0, Spot{ 5, 10, 0 }) == -1, "a player out of reach holds no one");
    }
    {
        Pair pairs[5];
        const bool four[4] = { true, true, true, true }, three[4] = { true, true, true, false },
                   two[4] = { true, true, false, false }, gap[4] = { true, true, false, true };
        Check(LinePairs(four, pairs) == 5 && pairs[0].first == 0 && pairs[0].second == 2 && pairs[2].first == 0 &&
                  pairs[2].second == 3 && pairs[4].first == 2 && pairs[4].second == 3,
            "four players: lines 1-3, 2-3, 1-4, 2-4, 3-4");
        Check(LinePairs(three, pairs) == 2 && pairs[1].first == 1 && pairs[1].second == 2, "three players: 1-3, 2-3");
        Check(LinePairs(two, pairs) == 0, "two players: the game's line only");
        Check(LinePairs(gap, pairs) == 2 && pairs[0].second == 3, "Player 4 without Player 3: 1-4, 2-4");
        Check(LineSkips("Portal - Warp Player to Location") && LineSkips("Player - Controller Rumble") &&
                  !LineSkips("Movement - Get Velocity"),
            "the other pairs' lines warp and rumble no one");
    }
    {
        Flight f;
        Check(!Flying(f, 10, 0.016) && Flying(f, FlightRise + 1, 0.016), "a fast rise starts a flight");
        Check(Flying(f, -5, 0.016) && Flying(f, 0.5f, 0.2), "a flight lasts while the height changes");
        Check(!Flying(f, 0.5f, 0.1), "a flight ends once the height holds");
        Flight g;
        Flying(g, FlightRise + 1, 0);
        Check(!Flying(g, -5, FlightLongest + 1), "a flight ends after the longest one");
        const Spot b = Beside(p1, Spot{ 100, 0, 0 }, LeashLanding);
        Check(std::fabs(b.x - LeashLanding) < 0.01f && b.z == 0 && b.y == 12, "beside: that far, a little above");
        Check(Jumped(Spot{ 0, 0, 0 }, Spot{ 10, 5, 0 }, 0.016) && !Jumped(Spot{ 0, 0, 0 }, Spot{ 3, 0, 2 }, 0.016) &&
                  !Jumped(Spot{ 0, 0, 0 }, Spot{ 10, 0, 0 }, 0.2) &&
                  !Jumped(Spot{ 0, 0, 0 }, Spot{ 30, -60000, 0 }, 0.016),
            "a scene's mark, not a step, a run through a slow frame or a menu's stage");
        const Spot moved = Along(Spot{ 115, 13, 89 }, Spot{ 125, 13, 91 }, Spot{ 125, 13, 94 });
        Check(std::fabs(moved.x - 115) < 0.01f && std::fabs(moved.z - 92) < 0.01f && moved.y == 15,
            "a follower moves as far as Player 1 did");
        const Spot far = Along(Spot{ 0, 10, 0 }, Spot{ 0, 10, 0 }, Spot{ 100, 0, 0 });
        Check(std::fabs(far.x - FollowGap) < 0.01f && far.z == 0, "a far follower lands FollowGap away");
        Check(OnPadWith(Spot{ 0, 40, 0 }, Spot{ 2, 41, 1 }) && !OnPadWith(Spot{ 0, 40, 0 }, Spot{ 35, 40, 0 }) &&
                  !OnPadWith(Spot{ 0, 40, 0 }, Spot{ 1, 50, 0 }),
            "on the pad: close across and level");
        const Spot ride = RideOffset(Spot{ 0, 40, 0 }, Spot{ 6, 41, 0 });
        Check(std::fabs(ride.x - RideGap) < 0.01f && ride.y == 0 && ride.z == 0, "a rider keeps RideGap at most");
        Check(ReportButtons(0x0010, ButtonA | 0x0001) == (0x0010 | ButtonA),
            "a report takes the others' A, not their pad");
        Settle st;
        Settled(st, 1, Spot{ 0, 0, 0 }, 0.1);
        Check(!Settled(st, 1, Spot{ 50, 0, 0 }, 0.1) && !Settled(st, 1, Spot{ 50, 10, 0 }, 0.1),
            "a scene's step or drop does not settle");
        Check(
            !Settled(st, 1, Spot{ 51, 10, 0 }, 0.1) && Settled(st, 1, Spot{ 52, 10, 0 }, 0.2), "settled after 0.25 s");
        Check(Settled(st, 1, Spot{ 52, 10, 0 }, 0), "no time, no change");
        Settle mv;
        bool late = false;
        for (int i = 0; i < 60; i++)
            late = Settled(mv, 1, Spot{ 0, float(i * 5), 0 }, 0.1);
        Check(late, "settled anyway after the longest wait");
    }
    to = Leash(p1, Spot{ 0, 10 - LeashWarpHeight - 1, 0 }, nullptr, warped);
    Check(warped && to.y == 12, "too far down: back by Player 1");
    to = Leash(p1, Spot{ 200, 10 + LeashWarpHeight + 1, 0 }, nullptr, warped);
    Check(!warped && to.x == 200, "Player 1 far below (falling): no one is pulled after them");
    const portalprompt::Prompt asked = ClassifyPrompt("need toy", 2);
    Check(
        asked.kind == portalprompt::Kind::Player && asked.player == 3, "'need toy' for player number 2 asks Player 3");
    Check(ClassifyPrompt("world", 0).kind == portalprompt::Kind::None, "no prompt in the world");
    Check(ClassifyPrompt("need toy", ~0u).kind == portalprompt::Kind::None, "no prompt without a player");
    {
        // A made-up marker picture: a soft dot, a bracket, a narrow "1" and a wider "2", white.
        const uint32_t size = 64, white = 0xFFFFFFFF;
        std::vector<uint32_t> picture(size * size, 0x00FFFFFF);
        auto fill = [&](uint32_t x0, uint32_t y0, uint32_t w, uint32_t h, uint32_t pixel) {
            for (uint32_t y = y0; y < y0 + h; y++)
                for (uint32_t x = x0; x < x0 + w; x++)
                    picture[y * size + x] = pixel;
        };
        fill(2, 2, 16, 16, 0x80808080);
        fill(2, 40, 2, 10, white);
        fill(30, 4, 4, 18, white);
        fill(44, 2, 12, 20, white);
        const auto numbers = markers::Numbers(picture, size, size);
        Check(numbers && numbers->first.x == 30 && numbers->first.width == 4 && numbers->second.x == 44 &&
                  numbers->second.height == 20,
            "the two numbers are the biggest white shapes, left one first");
        Check(!markers::Numbers(std::vector<uint32_t>(size * size, 0), size, size), "a picture without numbers");
        std::vector<uint32_t> blobs(size * size, 0x00FFFFFF);
        auto block = [&](uint32_t x0, uint32_t y0, uint32_t w, uint32_t h) {
            for (uint32_t y = y0; y < y0 + h; y++)
                for (uint32_t x = x0; x < x0 + w; x++)
                    blobs[y * size + x] = white;
        };
        block(2, 2, 30, 29);
        block(40, 40, 10, 10);
        Check(!markers::Numbers(blobs, size, size), "a wide shape and a small square: not numbers");
        fill(8, 26, 4, 16, white);
        Check(!markers::Numbers(picture, size, size), "a third shape as big: not the marker picture");
        Check(markers::Widened({ 30, 4, 4, 18 }, 9, size).x == 28 &&
                  markers::Widened({ 30, 4, 4, 18 }, 9, size).width == 9,
            "the 3 is widened about the 1's centre");
        Check(markers::Widened({ 60, 4, 4, 18 }, 9, size).x == 55, "kept inside the picture");
        std::vector<uint32_t> painted(size * size, white);
        markers::Paint(painted, size, size, { 10, 10, 2, 2 }, { 1, 0, 0, 0.5f }, 1);
        Check(painted[10 * size + 10] == white && painted[10 * size + 11] == 0x00FFFFFF &&
                  painted[9 * size + 9] == 0x00FFFFFF && painted[13 * size + 13] == white &&
                  painted[11 * size + 11] >> 24 == 128,
            "the old number cleared with its edge, the new one drawn");
    }
    if (failures == 0)
        printf("players: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
