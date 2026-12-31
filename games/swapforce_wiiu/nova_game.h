#pragma once

// What engines/alchemy/wiiu/nova asks of its game.
#include "ppc_config.h"
#include "ppc_context.h"
#include <string_view>

namespace nova
{
    constexpr const char* Xbox360Game = "swapforce"; // whose achievements it shares
    constexpr std::string_view FirstZone = "tutorial\\tutorial_a\\tutorial_a"; // a new game's
    constexpr std::string_view ZonePrefix; // zones are <area>/<map>/<map>, with backslashes
    constexpr bool BackslashZones = true;
    constexpr uint64_t EdgeFilterShader = 0x347B959E1079087D; // the pixel shader of Fxaa.igz
    // The game's own work as a zone loads, on the game's thread (nullptr: none).
    inline void (*const ZoneEntered)(PPCContext& ctx, uint8_t* base, std::string_view zone) = nullptr;
}
