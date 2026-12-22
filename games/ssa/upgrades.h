#pragma once

// Spyro's Adventure: whether a figure has every upgrade, for the "Gotta buy them all" achievement
// (upgrades_achievement.cpp). No game data.
#include <cstdint>

namespace ssaupgrades
{
    // The upgrade property's word: bits 0-7 the eight upgrades (7 the Soul Gem's), 8-9 the path chosen (1 or 2). The
    // bits above are not upgrades (11-12: how many other Skylanders of its element the save knows).
    constexpr uint32_t UpgradeBits = 0x3FF, FirstPathComplete = 0x1FF, SecondPathComplete = 0x2FF;

    constexpr bool Complete(uint32_t word)
    {
        const uint32_t upgrades = word & UpgradeBits;
        return upgrades == FirstPathComplete || upgrades == SecondPathComplete;
    }
}
