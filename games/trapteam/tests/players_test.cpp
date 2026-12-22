// Players 3 and 4's rules (extra_players.h): no disc, translated code or window.
#include "extra_players.h"
#include "marker_digits.h"
#include "portal_prompt.h"
#include <cmath>
#include <cstdio>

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
    Check(JoinPromptPlayers(0) == 0 && JoinPromptPlayers(4) == 4, "no join prompt with none or four");
    Check(WarpHeld(0) && WarpHeld(3.9) && !WarpHeld(4) && !WarpHeld(-1), "a warp held for 4 s after a return");
    Check(WarpEntryMinions(0) == 0 && WarpEntryMinions(1) == 1 && WarpEntryMinions(3) == 1,
        "a warped player comes back with up to three others in the world");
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
