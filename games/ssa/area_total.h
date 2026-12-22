#pragma once

// Spyro's Adventure: the number of areas a level's record asks for its Completion star, where the disc's level table
// has it wrong (area_total.cpp). No game data.
#include <cstdint>

namespace ssaprogress
{
    constexpr uint32_t DragonsPeak = 0x0E7237DC; // Level_046: 8 in the level table, 6 areas in the level

    // `total`, or the number of areas the level really holds when its record has the disc's wrong one. `level`: the
    // CRC-32 of "Level_NNN".
    constexpr uint32_t AreaTotal(uint32_t level, uint32_t total)
    {
        return level == DragonsPeak && total == 8 ? 6 : total;
    }
}
