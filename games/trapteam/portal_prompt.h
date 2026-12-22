#pragma once

#include "host/portal_prompt.h"
#include <cstdint>
#include <string_view>

// Trap Team's "place a Skylander on the portal" screen, a script's (games/trapteam/docs/toybox.md, "The game's
// prompt"): 'portal ui'.'cur mode' is the mode definition shown ('need toy' while a player is asked for a Skylander),
// 'portal ui'.'cur player state'.'player number' the player asked (0 to 3).
namespace trapteam
{
    inline portalprompt::Prompt ClassifyPrompt(std::string_view mode, uint32_t playerNumber)
    {
        if (mode == "need toy" && playerNumber < 4)
            return { portalprompt::Kind::Player, int(playerNumber) + 1 };
        return {};
    }

    // The game's portal screen text for a player its art has none for: the disc's 3D text exists for Players 1 and 2
    // only (3D_Font_Msg_<language>_P1 / _P2), so Players 3 and 4 get ours. Empty: the game's own.
    inline std::string_view CaptionPlayer(std::string_view mode, uint32_t playerNumber)
    {
        if (mode != "need toy")
            return {};
        return playerNumber == 2 ? "PLAYER THREE" : playerNumber == 3 ? "PLAYER FOUR" : std::string_view();
    }

    // The prompt as the game shows it now (the adapter's ReadPortalPrompt).
    portalprompt::Prompt ReadPortalPrompt();
    // Every frame with Players 3 and 4 on: while the portal screen asks Player 3 or 4, ours over the game, covering its
    // 3D text (Player 1's or 2's: ToyboxSetCaption).
    void PortalCaption();
}
