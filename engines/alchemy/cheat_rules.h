#pragma once

#include <cstdint>

// [<game>] cheats' Alchemy rules (docs/runtime/host/cheats.md): which calls a cheat changes, without game data.
namespace alchemy
{
    // The player stat change every gain and every purchase goes through (GAME_HOOK_PlayerStatChange): `stat` the stat's
    // index, `mode` 0 adds `amount`, 1 sets it (a figure's gold loaded), 2 and 3 clamp. "Infinite gold" zeroes a
    // negative add to the gold stat (a purchase), then sets the gold stat to the game's cap after any change of it.
    constexpr uint32_t StatAdd = 0;
    constexpr uint32_t StatSet = 1;

    inline bool KeepGold(uint32_t stat, uint32_t mode, double amount, uint32_t goldStat)
    {
        return stat == goldStat && mode == StatAdd && amount < 0;
    }

    inline bool FillGold(uint32_t stat, uint32_t goldStat) { return stat == goldStat; }

    // The XP and gold multiplier: a gain (a positive add) of the XP or the gold stat, times `factor`.
    inline double Multiplied(
        uint32_t stat, uint32_t mode, double amount, uint32_t xpStat, uint32_t goldStat, uint32_t factor)
    {
        return (stat == xpStat || stat == goldStat) && mode == StatAdd && amount > 0 ? amount * factor : amount;
    }

    // Revive: the portal's Load step sends a Skylander put back to "Dead" when Swap Force's character is neither kept
    // alive nor has health left, or when SuperChargers' and Imaginators' health fraction is within 5e-7 of 0.
    inline bool OutOfHealth(bool alive, int32_t health) { return !alive && health <= 0; }
    inline bool OutOfHealth(float fraction) { return fraction <= 5e-7f && fraction >= -5e-7f; }
}
