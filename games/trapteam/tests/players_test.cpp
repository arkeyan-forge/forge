// Players 3 and 4's rules (extra_players.h): no disc, translated code or window.
#include "extra_players.h"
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
    Check(JoinPromptPlayers(0) == 0 && JoinPromptPlayers(4) == 4, "no join prompt with none or four");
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
    to = Leash(p1, Spot{ 0, 10 + LeashWarpHeight + 1, 0 }, nullptr, warped);
    Check(warped && to.y == 12, "too far up or down: back by Player 1");
    const portalprompt::Prompt asked = ClassifyPrompt("need toy", 2);
    Check(
        asked.kind == portalprompt::Kind::Player && asked.player == 3, "'need toy' for player number 2 asks Player 3");
    Check(ClassifyPrompt("world", 0).kind == portalprompt::Kind::None, "no prompt in the world");
    Check(ClassifyPrompt("need toy", ~0u).kind == portalprompt::Kind::None, "no prompt without a player");
    if (failures == 0)
        printf("players: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
