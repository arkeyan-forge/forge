#pragma once

// What engines/alchemy/wiiu/nova asks of its game.
#include "ppc_config.h"
#include "ppc_context.h"
#include <string_view>

namespace imaginators
{
    void ChestsZoneEntered(PPCContext& ctx, uint8_t* base, std::string_view zone); // chests.cpp
}

namespace nova
{
    constexpr const char* Xbox360Game = "imaginators"; // whose achievements it shares
    constexpr std::string_view FirstZone = "2016/level_508/level_508"; // a new game's
    constexpr std::string_view ZonePrefix = "2016/"; // zones are <prefix><map>/<map>
    constexpr bool BackslashZones = false;
    constexpr uint64_t EdgeFilterShader = 0x29BD8AD3EE34C29B; // the pixel shader of Fxaa.igz
    // The game's own work as a zone loads, on the game's thread (nullptr: none).
    inline void (*const ZoneEntered)(
        PPCContext& ctx, uint8_t* base, std::string_view zone) = imaginators::ChestsZoneEntered;
}
