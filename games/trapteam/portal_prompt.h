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

    // The prompt as the game shows it now (the adapter's ReadPortalPrompt).
    portalprompt::Prompt ReadPortalPrompt();
}
