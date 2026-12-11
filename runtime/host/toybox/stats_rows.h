#pragma once

// The Edit screen's rows, in the order Up and Down walk them, as Arkeyan Launcher's Edit: what the figure has decides
// which rows it shows, its upgrades inline (a swapper's bottom's after the top's). Plain C++, so a test can drive it
// (ArkeyanToyboxStatsRowsTest).
#include <cstdint>
#include <vector>

namespace toybox::stats_rows
{
    enum class Row
    {
        Label, // the name in the lists
        Nickname,
        Level,
        Experience,
        Gold,
        Hat,
        HeroPoints,
        Heroic,
        Gearbits, // a vehicle's
        Villain, // a trap's
        Evolved,
        Captured, // a racing trophy's villain `index`
        SwapHalves,
        AllUpgrades, // the upgrades block's All (`index` 0: the top's, 1: the bottom's)
        NoUpgrades, // ...and None, beside it
        Upgrade, // the top's (or the figure's) upgrade `index`
        BottomUpgrade, // a swapper's bottom's upgrade `index`
        Cancel,
        Save,
    };

    struct Item
    {
        Row row = Row::Label;
        int index = 0;
        bool operator==(const Item&) const = default;
    };

    // What the figure has.
    struct Shape
    {
        bool progress = false; // a character: nickname to hero points
        bool heroic = false; // ...and Heroic Challenges: the running game has them
        bool gearbits = false; // a vehicle the game used (collection::EditsVehicle): its upgrades are the garage's
        bool trap = false; // a trap that holds villains
        int captured = 0; // a racing trophy's villains
        bool swapHalf = false; // a swapper's top or bottom
        // The upgrades by their index in the table, in the order shown (group by group).
        std::vector<int> upgrades{}, bottomUpgrades{};
    };

    inline std::vector<Item> Rows(const Shape& shape)
    {
        std::vector<Item> rows{ { Row::Label } };
        if (shape.progress)
            for (Row row : { Row::Nickname, Row::Level, Row::Experience, Row::Gold, Row::Hat, Row::HeroPoints })
                rows.push_back({ row });
        if (shape.progress && shape.heroic)
            rows.push_back({ Row::Heroic });
        if (shape.gearbits)
            rows.push_back({ Row::Gearbits });
        if (shape.trap)
            rows.insert(rows.end(), { { Row::Villain }, { Row::Evolved } });
        for (int i = 0; i < shape.captured; i++)
            rows.push_back({ Row::Captured, i });
        if (shape.swapHalf)
            rows.push_back({ Row::SwapHalves });
        // Each block led by All and None, as the launcher's.
        if (!shape.upgrades.empty())
            rows.insert(rows.end(), { { Row::AllUpgrades, 0 }, { Row::NoUpgrades, 0 } });
        for (int i : shape.upgrades)
            rows.push_back({ Row::Upgrade, i });
        if (!shape.bottomUpgrades.empty())
            rows.insert(rows.end(), { { Row::AllUpgrades, 1 }, { Row::NoUpgrades, 1 } });
        for (int i : shape.bottomUpgrades)
            rows.push_back({ Row::BottomUpgrade, i });
        rows.insert(rows.end(), { { Row::Cancel }, { Row::Save } });
        return rows;
    }

    // A number the player can type (A opens the keyboard in digits) as well as step.
    inline bool Typed(Row row)
    {
        return row == Row::Level || row == Row::Experience || row == Row::Gold || row == Row::HeroPoints ||
               row == Row::Heroic || row == Row::Gearbits;
    }

    // Left / Right held: how many steps one repeat makes, after `repeats` repeats in a row.
    inline int Faster(int repeats) { return repeats < 8 ? 1 : repeats < 24 ? 10 : 100; }

    // The Heroic Challenges count kept as its bits: the first `count` challenges done (the games count the bits).
    inline uint32_t HeroicBits(int count) { return count >= 32 ? 0xFFFFFFFFu : count <= 0 ? 0 : (1u << count) - 1; }
    inline int HeroicCount(uint32_t bits)
    {
        int count = 0;
        for (; bits != 0; bits &= bits - 1)
            count++;
        return count;
    }
}
