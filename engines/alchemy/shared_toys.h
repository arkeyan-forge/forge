#pragma once

#include <cstdint>
#include <string_view>
#include <ppc_context.h>

namespace alchemy
{
    // The shared collection's toys marked in the collectible system (shared_toys.cpp), once the game has loaded its
    // collection from the save; how many were.
    int ShareToys(PPCContext& ctx, uint8_t* base, uint32_t system);

    // A zone entered (zone.cpp): for a game that keeps its toys for every slot (GAME_SHARED_TOYS_ZONE), each zone but
    // its menu's, a new game's first included.
    void ShareToysAtZone(PPCContext& ctx, uint8_t* base, std::string_view zone);
}
