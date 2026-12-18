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
        Attack, // the attack of kind `index` (0 elemental, 1 primary, 2 specialist; collection::CrystalAttack)
        Mastered, // ...and its mastery (collection::CrystalMasteredBit)
        Upgrade, // bit `index` of figures::CrystalStats::upgrades: the Soul Gem's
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

    // `made`: the crystal on file has a creation; `soulGem`: its upgrade bit; `params`: how many.
    inline std::vector<Item> Rows(bool made, bool advanced, int soulGem, int params)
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
            for (int kind = 0; kind < 3; kind++)
                rows.insert(rows.end(), { { Row::Attack, kind }, { Row::Mastered, kind } });
            rows.push_back({ Row::Upgrade, soulGem });
        }
        rows.insert(rows.end(), { { Row::Cancel }, { Row::Save } });
        return rows;
    }
}
