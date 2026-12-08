#pragma once

// The Skylander Stats screen's rows and the order Up and Down walk them: a swapper adds its bottom's upgrades after the
// top's. Plain C++, so a test can drive it (ArkeyanToyboxStatsRowsTest).
#include <algorithm>
#include <array>
#include <span>

namespace toybox::stats_rows
{
    enum Row : int
    {
        Nickname,
        Hat,
        Level,
        Experience,
        Gold,
        PlayTime,
        HeroPoints,
        Heroic,
        Upgrades, // a swapper's top's
        Cancel,
        Save,
        BottomUpgrades, // a swapper only: a bottom keeps its own upgrades, the top carries the rest
    };

    inline std::span<const int> Order(bool swapper)
    {
        static constexpr std::array<int, 11> Plain = { Nickname, Hat, Level, Experience, Gold, PlayTime, HeroPoints,
            Heroic, Upgrades, Cancel, Save };
        static constexpr std::array<int, 12> Swapper = { Nickname, Hat, Level, Experience, Gold, PlayTime, HeroPoints,
            Heroic, Upgrades, BottomUpgrades, Cancel, Save };
        return swapper ? std::span<const int>(Swapper) : std::span<const int>(Plain);
    }

    // The row `by` steps (+1 Down, -1 Up) from `row`, round the ends; a row the screen does not show goes to the first.
    inline int Step(int row, int by, bool swapper)
    {
        std::span<const int> order = Order(swapper);
        auto at = std::find(order.begin(), order.end(), row);
        if (at == order.end())
            return order.front();
        int count = int(order.size()), index = int(at - order.begin());
        return order[size_t(((index + by) % count + count) % count)];
    }
}
