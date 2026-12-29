#pragma once

// The game's own objects an adapter asks about: the portal's prompt and the menus.
#include "host/portal_prompt.h"
#include <cstdint>

namespace nova
{
    // CMagicMoment, the "place your Skylander" screen: what it does, why, and for whom.
    struct MagicMoment
    {
        uint32_t state = 0, reason = 0, player = ~0u;
        bool operator==(const MagicMoment&) const = default;
    };
    MagicMoment ReadMagicMoment();

    // The prompt `classify` reads in the screen, once it has held as long as on the Xbox 360: the screen passes through
    // Idle even with the Skylander on the portal, and the game reads the figure about a second later.
    portalprompt::Prompt HeldPrompt(portalprompt::Prompt (*classify)(const MagicMoment& moment));

    // The pause menu, the options, the shops.
    bool MenuOpen();
}
