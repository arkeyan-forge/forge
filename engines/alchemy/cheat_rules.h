#pragma once

#include <cstdint>

// [<game>] cheats' Alchemy rules (docs/runtime/host/cheats.md): which calls a cheat changes, without game data.
namespace alchemy
{
    // The player stat change every gain and every purchase goes through (GAME_HOOK_PlayerStatChange): `stat` the stat's
    // index, `mode` 0 adds `amount`, 1 sets it (a figure's gold loaded), 2 and 3 clamp. "Infinite gold" zeroes a
    // negative add to the gold stat only: gains, the figure's own gold and every other stat stay as they are.
    constexpr uint32_t StatAdd = 0;

    inline bool KeepGold(uint32_t stat, uint32_t mode, double amount, uint32_t goldStat)
    {
        return stat == goldStat && mode == StatAdd && amount < 0;
    }
}
