#pragma once

// A creation crystal's Edit rows, in the order Up and Down walk them: two tabs, Stats (a made crystal edits like a
// Skylander: name, level, experience, gold, upgrades) and Advanced (class, element, parts; on a blank crystal, the way
// to its first creation). Plain C++, so a test can drive it (ArkeyanToyboxCreationRowsTest).
#include <vector>

namespace toybox::creation_rows
{
    enum class Row
    {
        Tab, // Stats or Advanced
        Name,
        Level,
        Experience,
        Gold,
        AllUpgrades,
        NoUpgrades,
        Upgrade, // bit `index` of figures::CrystalStats::upgrades
        Class,
        Element,
        Param, // figures::CrystalParams()[index]
        Cancel,
        Save,
    };

    struct Item
    {
        Row row = Row::Name;
        int index = 0;
        bool operator==(const Item&) const = default;
    };

    // `made`: the crystal on file has a creation; `upgrades` and `params`: how many of each.
    inline std::vector<Item> Rows(bool made, bool advanced, int upgrades, int params)
    {
        std::vector<Item> rows{ { Row::Tab } };
        if (advanced)
        {
            rows.insert(rows.end(), { { Row::Class }, { Row::Element } });
            for (int i = 0; i < params; i++)
                rows.push_back({ Row::Param, i });
        }
        else if (made)
        {
            rows.insert(rows.end(), { { Row::Name }, { Row::Level }, { Row::Experience }, { Row::Gold },
                                        { Row::AllUpgrades }, { Row::NoUpgrades } });
            for (int i = 0; i < upgrades; i++)
                rows.push_back({ Row::Upgrade, i });
        }
        rows.insert(rows.end(), { { Row::Cancel }, { Row::Save } });
        return rows;
    }
}
