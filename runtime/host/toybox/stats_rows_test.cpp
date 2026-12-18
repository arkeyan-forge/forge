// The Edit screen's rows (host/toybox/stats_rows.h): no font, window or game needed.
#include "host/toybox/stats_rows.h"
#include <algorithm>
#include <cstdio>

namespace
{
    int g_checks, g_failures;

    void Check(bool condition, const char* what, int line)
    {
        g_checks++;
        if (!condition)
        {
            g_failures++;
            fprintf(stderr, "FAIL line %d: %s\n", line, what);
        }
    }
#define CHECK(condition) Check((condition), #condition, __LINE__)
}

int main()
{
    using namespace toybox::stats_rows;
    auto has = [](const std::vector<Item>& rows, Row row) {
        return std::any_of(rows.begin(), rows.end(), [row](const Item& item) { return item.row == row; });
    };

    // A character in a game with Heroic Challenges: the name in the lists first, no play time row, its upgrades inline
    // after All and None in the order given (group by group), Cancel and Save last.
    const std::vector<Item> plain =
        Rows({ .progress = true, .heroic = true, .upgrades = { 0, 2, 1 }, .bottomUpgrades = {} });
    CHECK((plain == std::vector<Item>{ { Row::Label }, { Row::Nickname }, { Row::Level }, { Row::Experience },
                        { Row::Gold }, { Row::Hat }, { Row::HeroPoints }, { Row::Heroic }, { Row::AllUpgrades, 0 },
                        { Row::NoUpgrades, 0 }, { Row::Upgrade, 0 }, { Row::Upgrade, 2 }, { Row::Upgrade, 1 },
                        { Row::Cancel }, { Row::Save } }));
    // A game with none (Swap Force and later): no Heroic Challenges row.
    CHECK(!has(Rows({ .progress = true, .upgrades = { 0, 1, 2 }, .bottomUpgrades = {} }), Row::Heroic));

    // A swapper's top: no Swap halves (it is on the figure page), the top's upgrades, then the bottom's, each block after its All and None.
    const std::vector<Item> swapper = Rows({ .progress = true, .upgrades = { 0, 1 }, .bottomUpgrades = { 0, 1 } });
    auto at = [&](Item item) { return std::find(swapper.begin(), swapper.end(), item) - swapper.begin(); };
    CHECK(at({ Row::HeroPoints }) + 1 == at({ Row::AllUpgrades, 0 }));
    CHECK(at({ Row::NoUpgrades, 0 }) + 1 == at({ Row::Upgrade, 0 }));
    CHECK(at({ Row::Upgrade, 1 }) + 1 == at({ Row::AllUpgrades, 1 }));
    CHECK(at({ Row::NoUpgrades, 1 }) + 1 == at({ Row::BottomUpgrade, 0 }));
    CHECK(at({ Row::BottomUpgrade, 1 }) + 1 == at({ Row::Cancel }));

    // A trap: its name, its villain and whether evolved; no character rows.
    const std::vector<Item> trap = Rows({ .trap = true, .upgrades = {}, .bottomUpgrades = {} });
    CHECK((trap ==
           std::vector<Item>{ { Row::Label }, { Row::Villain }, { Row::Evolved }, { Row::Cancel }, { Row::Save } }));
    CHECK(!has(trap, Row::Level) && !has(trap, Row::Upgrade));

    // A racing trophy: one row per villain it captures.
    const std::vector<Item> trophy = Rows({ .captured = 2, .upgrades = {}, .bottomUpgrades = {} });
    CHECK((trophy == std::vector<Item>{
                         { Row::Label }, { Row::Captured, 0 }, { Row::Captured, 1 }, { Row::Cancel }, { Row::Save } }));

    // A driven vehicle: its gearbits, then its shield's and weapon's levels; no character rows.
    const std::vector<Item> vehicle = Rows({ .gearbits = true, .upgrades = { 0, 5 }, .bottomUpgrades = {} });
    CHECK((vehicle == std::vector<Item>{ { Row::Label }, { Row::Gearbits }, { Row::AllUpgrades, 0 },
                          { Row::NoUpgrades, 0 }, { Row::Upgrade, 0 }, { Row::Upgrade, 5 }, { Row::Cancel },
                          { Row::Save } }));
    // With the disc's table: the two levels, then each kind's fitted mod and its four to unlock.
    const std::vector<Item> modded =
        Rows({ .gearbits = true, .upgrades = {}, .bottomUpgrades = {}, .gauges = true, .mods = true });
    CHECK((std::vector<Item>(modded.begin(), modded.begin() + 11) ==
           std::vector<Item>{ { Row::Label }, { Row::Gearbits }, { Row::AllUpgrades, 0 }, { Row::NoUpgrades, 0 },
               { Row::Gauge, 0 }, { Row::Gauge, 1 }, { Row::ModFitted, 0 }, { Row::ModUnlocked, 0 },
               { Row::ModUnlocked, 1 }, { Row::ModUnlocked, 2 }, { Row::ModUnlocked, 3 } }));
    CHECK(modded.size() == 6 + 3 * 5 + 2 && modded[16] == (Item{ Row::ModFitted, 2 }) &&
          modded[20] == (Item{ Row::ModUnlocked, 11 }));
    // One never driven: its name only.
    CHECK((Rows({}) == std::vector<Item>{ { Row::Label }, { Row::Cancel }, { Row::Save } }));

    // Numbers typed; the others are not.
    CHECK(Typed(Row::Gold) && Typed(Row::Experience) && Typed(Row::Level) && Typed(Row::HeroPoints) &&
          Typed(Row::Heroic) && Typed(Row::Gearbits));
    CHECK(!Typed(Row::Hat) && !Typed(Row::Nickname) && !Typed(Row::Upgrade));

    // Held: one step, then ten, then a hundred.
    CHECK(Faster(0) == 1 && Faster(7) == 1 && Faster(8) == 10 && Faster(23) == 10 && Faster(24) == 100);

    // Heroic Challenges: the count kept as its first bits.
    CHECK(HeroicBits(0) == 0 && HeroicBits(3) == 7 && HeroicBits(32) == 0xFFFFFFFFu && HeroicBits(40) == 0xFFFFFFFFu);
    CHECK(HeroicCount(HeroicBits(17)) == 17 && HeroicCount(0x80000001u) == 2);

    printf("%d checks, %d failures\n", g_checks, g_failures);
    puts(g_failures ? "FAIL: stats rows" : "PASS: stats rows: one Edit screen, upgrades inline, typed numbers");
    return g_failures ? 1 : 0;
}
